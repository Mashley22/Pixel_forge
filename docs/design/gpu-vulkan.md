# Vulkan and Unified Compute

## Problem

PixelForge has no GPU layer. The engine needs a Vulkan-based rendering and
compute subsystem, and — more importantly — a way to express work that can
run on **either the CPU or the GPU** (or be *split* across both) through one
API, with one synchronization model, so callers never hand-write dispatch
or semaphore plumbing.

This document records the agreed decisions (dependencies, layer placement)
and proposes the architecture for the GPU layer and the unified compute
abstraction.

> **Current status:** the implemented GPU layer in `libs/gpu` is the headless
> compute subset (see `docs/architecture/general.md`). It links only
> `volk::volk` and `PixelForge_core`, routes validation messages through
> `log::ConsoleBackend`, and has no SDL3 dependency, Alloc integration, or
> unified compute graph/executor yet. The decisions below describe the target
> design.

## Decisions already made

- **Dependencies are acceptable**: volk (Vulkan loader) and SDL3
  (windowing, input, events, `VkSurface`) are vendored as submodules under
  `extern/`.
- **Layer placement**: the GPU layer lives in `pf::gpu` and sits **above
  Alloc** in the layer stack:

  ```
  Core → Containers / Mem Lower → Log → Mem Upper (Alloc) → GPU
  ```

  `pf::gpu` may depend on everything below it; nothing below may depend on
  it. `Alloc` now exists as an experimental layer (`PixelForge.alloc:`
  `virtual_memory` — OS page `Reservation` with commit/decommit and
  protection flags). Device memory still comes from `vkAllocateMemory`, not
  `mmap`, so the GPU layer uses Alloc only where page-backed host staging
  is warranted; early phases bootstrap against `Core`, `Mem`, and `Log`
  alone.
- **Kernel source language: deferred.** Kernels reach the API as SPIR-V
  bytes, and `.spv` artifacts are checked in, so no kernel compiler is a
  build or CI dependency. The source-language and toolchain decision is
  deliberately deferred. See "Kernel source language".
- **Command buffers** come from an arena-reset pool reset per frame.

## Dependencies

| Dependency | License | Role |
|---|---|---|
| `extern/volk` | MIT | Runtime Vulkan entry-point loading; one `.c` + one header. |
| `extern/SDL` (SDL3) | Zlib | Window, `VkSurface` creation, input, event loop. |
| Vulkan headers | — | `find_package(Vulkan)` for headers only; **never link `libvulkan`** — volk loads it at runtime. |

No kernel compiler is part of the build at all: `.spv` artifacts are
checked in (see "Kernel source language" for the deferred toolchain
decision), keeping the dependency surface at exactly volk + SDL3.

CMake wiring:

- New target `PixelForge_gpu` (object library), registered like the other
  subsystems via `target_cxx_modules_public`, linked against
  `PixelForge_core` (including logging), `PixelForge_mem`,
  `PixelForge_containers`, and `PixelForge_alloc` (page-backed staging;
  unused by the early phases).
- `find_package(Vulkan REQUIRED)` for headers; `volk` built from source as
  part of the tree; SDL3 via `add_subdirectory(extern/SDL)` with
  static-by-default options and its test programs disabled.
- GPU tests are gated behind the `PIXELFORGE_GPU_TEST` option, **on by
  default**: configure with `-DPIXELFORGE_GPU_TEST=OFF` on machines
  without the Vulkan SDK. Tests `SKIP()` when no Vulkan loader or device
  is present, and CI installs the SDK plus Mesa lavapipe so the suite runs
  on software Vulkan.

## Module layout

Umbrella module `PixelForge.gpu`, namespace `pf::gpu`, with public
partitions following the existing per-directory pattern:

```
libs/gpu/
  gpu.cppm                  PixelForge.gpu;        (umbrella)
  loader/loader.cppm        PixelForge.gpu:loader        volk init, VkResult→pf error mapping
  device/device.cppm        PixelForge.gpu:device       instance, physical device, queue selection
  device/queues.cppm        PixelForge.gpu:queues
  memory/device_buffer.cppm PixelForge.gpu:memory       device allocations, staging, residency
  sync/signal.cppm          PixelForge.gpu:sync         unified signals (see below)
  compute/kernel.cppm       PixelForge.gpu:compute      Kernel records, SPIR-V modules, pipelines
  compute/graph.cppm        PixelForge.gpu:graph        task graph: nodes, hazards, placement
  compute/executor.cppm     PixelForge.gpu:executor     placement decisions, submission
  surface/window.cppm       PixelForge.gpu:surface       SDL3 window + swapchain + frame loop
```

Conventions that carry over from the rest of the library:

- **No hidden allocation.** Graph nodes, command-buffer scratch, and signal
  storage live in caller-provided storage (arenas), exactly like `Job`
  payloads and container storage. The GPU layer allocates Vulkan objects,
  not host memory.
- **Error policy**: `VkResult` is converted at the `loader` boundary into
  the `pf` error policy (`PF_REQUIRE` for programmer error, error
  values/exception for runtime failure per the existing `errors`
  conventions). Vulkan validation-layer messages currently route through
  `log::ConsoleBackend`; fast-logger routing is planned.
- **Observability**: GPU timestamp queries and per-queue submission stats
  are emitted through the existing logging layer, reusing the Job-based
  collection the fast backend already provides.

## Kernel source language

**Decision: deferred.** The `Kernel` record holds SPIR-V bytes and does not
care which front end produced them, so the source-language and toolchain
choice does not affect the API shape. Until it is made, `.spv` artifacts
are checked in and no kernel compiler is a build or CI dependency. How
the CPU implementation (`Cpu_fn`) and the SPIR-V module are kept
equivalent is part of the deferred decision.

## Unified compute

The central requirement: an operation that *can* run on GPU and CPU should
be expressible once, schedulable on either, splittable across both, and
synchronized with the same API regardless of where it ran.

### Signal: one synchronization primitive

The enabling Vulkan feature is the **timeline semaphore**: it can be
signalled and waited on from *both* the host (`vkSignalSemaphore`,
`vkWaitSemaphores`) and the GPU (queue submit / pipeline stages), with a
monotonic `uint64_t` value instead of a binary flag.

`pf::gpu::Signal` is the unified token:

- When GPU work is involved, it **is** a timeline semaphore + value.
- For CPU-only subgraphs, it degenerates to an atomic counter the executor
  signals when the last CPU job of a node completes (a CPU signal can be
  *promoted* to a timeline semaphore by signalling it from the host).

Consequences:

- GPU→CPU, CPU→GPU, GPU→GPU, CPU→CPU dependencies are all expressed the
  same way: `signal_after(node)` / `wait_before(node, signal)`.
- The CPU-side join needs the (still unimplemented) **job executor**: the
  last job of a split chunk decrements a countdown; the last one out
  signals. `Job` the record already carries enough payload for this.

### Residency-aware buffers

`pf::gpu::GpuBuffer` (or a residency descriptor over an existing
`pf::Buffer`) tracks where the bytes currently live:

```
Residency::host | Residency::device
```

Residency is *data the placement policy consumes*, not something the caller
manages: uploads/downloads are themselves nodes in the graph, inserted
automatically when a consumer needs the data elsewhere. Host-visible
staging copies use the existing `pf::mem` arenas.

### Kernel: one operation, two implementations

A kernel is a record in the engine's established style — a trivial struct,
no ownership, caller-managed storage:

```cpp
struct Kernel {
  struct Desc {
    std::string_view name;
    Buffer_use inputs[Kernel_desc::max_buffers];   // read / mut / append
    std::span<const std::uint32_t> spirv;          // GPU implementation
    std::uint32_t local_size;                      // workgroup size
  };

  using Cpu_fn = void (*)(const Cpu_context&) PF_NOEXCEPT;
  Desc desc;
  Cpu_fn cpu;   // optional: nullptr means GPU-only
};
```

- `Buffer_use` declares how each buffer is accessed (read / mutate /
  append). This is what drives hazard ordering **and** placement legality.
- The **CPU implementation** receives a chunk: a `Cpu_context` carrying
  typed spans over the (host-resident) buffer ranges plus the element
  subrange. It fits the `Job` payload model.
- The **GPU implementation** is the SPIR-V module; element ranges arrive
  as push constants, buffer bindings come from the node's buffer list.
  No dispatch code exists outside the executor.
- A kernel with `cpu == nullptr` and no SPIR-V is a precondition failure;
  a kernel with only one of the two restricts placement to that side.

### Task graph

`Graph` is a per-frame (or per-batch) record of nodes in caller-provided
storage:

```cpp
Graph g{arena};

auto src = g.host_data(source_span);          // host-resident input
auto dst = g.device_data<float>(count);       // device-resident output

g.apply(blur_kernel, src, dst);              // placement: auto
g.apply(blur_kernel, dst, dst, Placement::cpu);
auto done = g.signal_after(g.last());        // explicit join point
g.download(dst, destination_span);            // copy-back node
```

- **Hazards are automatic**: `read`-after-`mutate`, `mutate`-after-`mutate`
  etc. over the same buffer produce the ordering edges, exactly like a
  frame graph's hazard tracking. Explicit signals add joins the declared
  uses cannot express (e.g. splitting, external waits).
- Node types: `apply` (kernel over a range), `upload` / `download`
  (residency moves), `signal` / `wait` (manual ordering).
- The builder only *records*; nothing runs until `run()`.

### Placement and splitting

`Placement` per node:

```
auto_     // executor decides
cpu       // all-CPU: range chunked across job-executor workers
gpu       // all-GPU: one dispatch (or ceil(n/local_size) workgroups)
split     // both: executor picks the split point
```

Inputs to the `auto_`/`split` decision, in order of importance:

1. **Legality** — no CPU implementation, or no compute-capable device,
   removes one side entirely.
2. **Residency** — host-resident data favours CPU (avoids upload); device
   residency favours GPU (avoids readback).
3. **Range size** — a small tail chunk is not worth a dispatch (~µs of
   submit latency), so `split` typically gives the GPU the bulk and the
   CPU the remainder, or the whole thing to the CPU below a threshold.
4. **Per-kernel cost model** — initially a static hint on the `Desc`
   (elements per µs on each side); later calibrated by the executor from
   observed timings logged through the existing fast logger.

A split node is internally three nodes: CPU chunk (a countdown job set),
GPU chunk (a dispatch), and a join that both signal. Downstream nodes wait
on the join like any other signal — the caller cannot tell where the work
ran, which is the point.

### Executor

`ComputeExecutor` owns the device, the job-executor handle, and the
per-frame submission state:

```cpp
ComputeExecutor executor{device, job_system, executor_arena};
Signal done = executor.run(g);
done.wait();                       // host wait — same API for both sides
```

Per `run()`:

1. Topologically order nodes; derive hazard edges.
2. Choose placement per node (policy above); expand splits.
3. Insert residency transfers.
4. Record GPU nodes into command buffers (batched per submit, ordered by
   timeline semaphore values instead of barriers where possible), enqueue
   CPU nodes as jobs that signal on completion.
5. Submit; return the final signal.

Single-threaded bring-up does not require the job executor: with workers =
1, CPU nodes run inline at their dependency point. The full split path
lands with the executor (phase 4 below).

## Phasing

Each phase is buildable and testable on its own; nothing later is required
by anything earlier.

1. **Vendoring + bootstrap** — submodules, CMake wiring, volk init,
   instance creation, physical-device selection. First test: enumerate a
   device under `PIXELFORGE_GPU_TEST`.
2. **Headless compute** — device-local buffer, upload, compute dispatch
   on a checked-in SPIR-V module, readback, assert results in Catch2. No
   SDL involved. This forces `loader`, `device`, `memory`, and
   `compute/kernel` into existence.
3. **Presentation** — SDL3 window, `VkSurface`, swapchain, basic frame
   loop with correct acquire/present sync. `surface` module.
4. **Job executor** (CPU side, independent of Vulkan) — the deferred job
   scheduler. Required before any split; already a known TODO.
5. **Signals + graph** — `Signal`, hazard tracking, single-placement
   nodes (`cpu` / `gpu`), residency transfers.
6. **`auto_` placement + splits** — cost hints, split expansion, joins.
7. **Calibration** — executor observes timing via GPU timestamps and job
   completion, feeds placement decisions.

## Testing

- GPU tests live in `validation/gpu/`, registered like other validation
  targets, gated behind `PIXELFORGE_GPU_TEST` (implies a device check at
  test-start; `SKIP()` when no Vulkan device, so CI without GPUs still
  passes honestly).
- CI can exercise the full pipeline on **Mesa lavapipe** (software Vulkan)
  for correctness; performance validations stay on real hardware and are
  reported as environment-dependent, matching the existing `perf_val`
  policy.
- Vulkan validation layers enabled (debug builds) with messages routed
  through `log::ConsoleBackend`; validation errors fail the test.

## Open questions

1. **Job executor home** — core (it is CPU infrastructure) with the GPU
   executor consuming it, matching the existing `Job` record location?
   Under consideration.
2. **Kernel source language and toolchain** — deferred by choice; the
   API is toolchain-agnostic (SPIR-V bytes, checked-in artifacts), so the
   decision only has to land before real kernels are written.

Everything else in this document is settled: dependencies (volk + SDL3),
layer placement (`pf::gpu` above Alloc), command buffers (arena-reset per
frame), and staging memory (`pf::mem` arenas for small copies,
`pf::alloc::Reservation` for page-backed staging where large uploads
warrant it).
