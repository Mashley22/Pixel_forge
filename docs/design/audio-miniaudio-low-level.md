# Audio: miniaudio low-level integration

## Current state

`extern/miniaudio` is vendored as a submodule (0.11.x), gated by
`PIXELFORGE_AUDIO_TEST`, and compiled into the `miniaudio` static target.
`PixelForge.audio` wraps miniaudio's **low-level** API: `ma_context`,
`ma_device`, and `ma_decoder`, with `MiniaudioError` translating the vendored
`MiniaudioResult` in `libs/audio/modules/types.cppm`. Native miniaudio enums
(`ma_result`, `ma_format`, `ma_backend`) are vendored as `MiniaudioResult`,
`PcmFormat`, and `Backend` with `to_native` / `from_native` conversions; the
device callback and its opaque handle are vendored as `DataCallback` and
`DeviceHandle`. The audio tests run headlessly.

## Goal and scope

Build a thin C++ layer over miniaudio's **low-level** API: `ma_context`,
`ma_device`, `ma_decoder`, and the device data callback. Audio remains an
optional layer depending on Core only (`docs/architecture/general.md`); no
reverse dependency is introduced.

In scope for this roadmap: playback, decoding (file and memory), looping,
seeking, per-source gain, mixing several sources, device selection and
enumeration, format conversion, and headless tests.

Deferred: capture, spatialization/3D audio, filters/effects, visualisation,
and wiring PF allocators into miniaudio.

### Decisions

1. **Low-level only.** `PixelForge.audio` exposes only wrappers over
   miniaudio's low-level API; `MA_NO_ENGINE`, `MA_NO_NODE_GRAPH`, and
   `MA_NO_RESOURCE_MANAGER` disable the higher-level API at compile time.
2. **Use our own containers.** Command handoff uses
   `pf::adapters::SPSCRingQueue` with caller-provided storage; PCM scratch is
   preallocated in our own wrappers. No `ma_pcm_rb` / `ma_mutex`. Audio gains
   a dependency on `PixelForge_containers`, so `docs/architecture/general.md`
   is updated when the migration lands (Phase 4.4).
3. **No allocator work yet.** miniaudio keeps its default allocation
   callbacks; PF allocator integration is out of scope. Storage for PF
   containers is owned by `Engine` / `Sound` (fixed-capacity `std::array` or
   `std::unique_ptr` storage) and sized at construction.

## Non-negotiable invariants

- The data callback runs on miniaudio's audio thread: no exceptions, no
  allocations, no logging, and no blocking calls in that path. Failures are
  recorded as `MiniaudioResult` in atomics and observed from the control thread.
- `ma_decoder` is only touched by whichever thread owns it; handoff to the
  audio thread happens before the device starts, or through a preallocated
  `SPSCRingQueue` of trivially copyable commands.
- Only non-throwing container paths (`try_push` / `try_pop` with a trivial
  command type) are used in the callback; `PF_REQUIRE` checks and storage
  setup happen at construction on the control thread.
- Ownership order is `Context` → `Device` → `Sources`; destructors unwind in
  reverse. Types owning miniaudio state are non-copyable; references passed
  to constructors are `PF_LIFETIMEBOUND`. Caller-provided container storage
  must outlive the queue that borrows it.
- `throw_on_failure` is called only from control-thread code, never from a
  callback. `MiniaudioResult::AtEnd` is treated as a normal end-of-source condition.
- Every task keeps the debug and release test suites green; no task lands a
  build with an API half-migrated.

### Error reporting shape

Control-thread calls (`ma_context_init`, `ma_device_init` / `start` / `stop`,
`ma_decoder_init*`, converter init, enumeration) keep throwing through the
existing `throw_on_failure` / `MiniaudioError`.
`MiniaudioResult::NotImplemented` from `ma_device_set_master_volume` is a
documented no-op rather than a failure.

The device data and notification callbacks return `void`: they cannot throw
or report a result directly. Each `Engine` therefore owns
`std::atomic<MiniaudioResult> m_pending_error{MiniaudioResult::Success}`.
Callback failures (`ma_decoder_read_pcm_frames`,
`ma_data_converter_process_pcm_frames`, a command-ring overflow mapped to
`MiniaudioResult::Busy`, a device notification mapped to
`MiniaudioResult::Unavailable`) are published with a first-error-wins
compare-exchange and release ordering. `MiniaudioResult::AtEnd` is a normal
end-of-source condition, not an error. `Engine::poll_error()` consumes the
result with an acquire-exchange back to `MiniaudioResult::Success`; a
`check_error()` helper can turn it into a `MiniaudioError` on the control
thread.

One atomic keeps the callback path allocation-free and avoids torn
multi-field state; later failures are usually consequences of the first one.
If source identity or frame position is needed later, publish those in
separate atomics before publishing the result. `Engine` uninitializes the
device before destroying callback state.

## Roadmap

Each phase is one small PR (or a couple of commits) and is independently
reviewable. Phases 1–3 add the low-level wrappers; Phase 4 builds the façade
on top of them.

### Phase 0 — Groundwork (no public API change)

- [x] **0.1** Recorded the decisions above (low-level only, own containers,
      no allocator work). `docs/architecture/general.md` is updated in Phase 4.4
      when the dependency actually exists.
- [ ] **0.2** Add a throwaway validation case that drives `ma_context` with
      an explicit `ma_backend_null` backend and a raw `ma_device` whose data
      callback increments an atomic frame counter. This establishes the
      headless harness without any PF wrapper. *Files:* `validation/audio/`.
      *Verify:* test passes on clang and GCC with no audio hardware.
- [x] **0.3** Ratified the error-reporting shape below, including
      `MiniaudioResult::NotImplemented` as a soft failure for master volume. *Verify:* a
      `poll_error()` test in Phase 3.

### Phase 1 — Context and device wrappers

- [ ] **1.1** Add `libs/audio/modules/context.cppm`: `ContextConfig`
      (explicit backend list, null-backend mode) and RAII `Context` over
      `ma_context_init` / `ma_context_uninit`, using `throw_on_failure`.
      Export from `PixelForge.audio:context`. *Verify:* headless init/uninit
      test; native handle accessor.
- [ ] **1.2** Add `libs/audio/modules/device.cppm`: `DeviceConfig` (format,
      channels, sample rate, period, user data, callbacks) and RAII `Device`
      over `ma_device_init` / `ma_device_start` / `ma_device_stop` /
      `ma_device_uninit`. `Device::dispatch_data_` forwards miniaudio's
      callback to the caller's `DataCallback` with a `DeviceHandle`, frame
      count, and `user_data`; a null callback is replaced by a private no-op
      so starting a device is always safe. Phase 4 passes an `Engine` static
      handler plus `this` through the same config.
      *Verify:* `is_started`, `sample_rate`, `channels` accessors tested with
      the null device; start/stop/uninit in that order.
- [ ] **1.3** Cover master volume via `ma_device_set_master_volume` /
      `ma_device_get_master_volume`, accepting a documented soft-failure
      result where the backend does not implement it. *Verify:* test allowing
      both success and the agreed soft-failure code.
- [ ] **1.4** Register the new partitions in `libs/audio/CMakeLists.txt` and
      add `validation/audio/test_context.cpp`, `test_device.cpp`.
      *Verify:* `debug_validation`, `gcc_debug_validation`, format and lint.

### Phase 2 — PCM sources (no audio thread involved)

- [ ] **2.1** Add `libs/audio/modules/decoder.cppm`: `DecoderConfig`
      (requested output format/channels/rate),
      and RAII `Decoder` over `ma_decoder_init_file` / `ma_decoder_init_memory`
      / `ma_decoder_read_pcm_frames` / `ma_decoder_seek_to_pcm_frame` /
      `ma_decoder_uninit`. Expose `length`, `cursor`, `data_format`.
      Configure decoder output to the device format so miniaudio handles
      per-source conversion. *Verify:* decode the existing WAV fixture to
      interleaved f32, check frame count, cursor movement, seek, and
      `MA_AT_END`; missing file still yields `MiniaudioError`.
- [ ] **2.2** Add an owning in-memory PCM source over `ma_audio_buffer`
      (and `ma_audio_buffer_ref` for non-owning data) for synthesized tones
      and deterministic tests. *Verify:* generate a sine buffer and read it
      back frame-for-frame.
- [ ] **2.3** Define a small `Source` interface (`read_frames(float*, frames)`
      returning the number of frames written, `reset()`, `looping()`,
      `gain()`), and a `Mixer` that sums N sources into a caller-provided
      buffer with clipping. Keep rendering a pure function callable from
      tests. *Verify:* two-source mix test with known sample values; no
      device required.
- [ ] **2.4** Register partitions and add `validation/audio/test_decoder.cpp`,
      `test_mixer.cpp`. *Verify:* clang + GCC debug suites.

### Phase 3 — Real-time data path

- [ ] **3.1** Implement a preallocated command ring using
      `pf::adapters::SPSCRingQueue<Command>` (Play / Stop / SetGain / Seek)
      with caller-provided `ObjectStorage<Command>` owned by `Engine`: power
      of two capacity, storage outliving the queue, `try_push` / `try_pop`
      only. If more than one control thread can enqueue, switch to
      `pf::adapters::MPSCRingQueue` instead. Add `PixelForge_containers` to
      the `PixelForge_audio` link interface. *Verify:* single-threaded ring
      ordering test plus a concurrent producer/consumer test.
- [ ] **3.2** Wire `Device`'s data callback to the mixer: zero the output
      buffer, drain commands, render frames, convert/store callback errors
      in atomics, and never throw. Handle end-of-source by looping or
      marking the source finished. *Verify:* deterministic `render()` output
      test; null-backend callback advances a frame counter.
- [ ] **3.3** Add a lifecycle test that repeatedly starts/stops the device
      while the control thread mutates source gain and loop state.
      *Verify:* `tsan_validation` and `asan_validation` audio tests pass;
      no data races or leaks reported.
- [ ] **3.4** Decide whether format conversion needs `ma_data_converter`
      beyond the decoder's built-in conversion; add a converter with
      preallocated heap only if mixing requires it (still no PF allocator
      integration). *Verify:* test a 16-bit/44.1 kHz source against an
      f32/48 kHz device and assert correct output.

### Phase 4 — Façade

- [ ] **4.1** Add `libs/audio/modules/engine.cppm` so `Engine` owns
      `Context` + `Device` + `Mixer`: `EngineConfig` selects backend(s),
      device format/rate, and period; expose `start`, `stop`, `set_volume`,
      `volume`, `sample_rate`, `channels`, `poll_error`, and native handles.
      *Verify:* engine tests.
- [ ] **4.2** Add `Sound` so it owns a `Decoder` + gain/loop/playing
      state: `Sound(Engine&, path, ...)`, `start`, `stop`, `seek`, `set_looping`,
      `set_volume`, `is_playing`, with `PF_LIFETIMEBOUND` on the engine
      reference. Keep it non-copyable/non-movable for now. *Verify:* sound
      tests, including the WAV fixture.
- [ ] **4.3** Define only the decoder-side flags/configuration needed by
      `Sound`; keep `test_types.cpp` focused on result translation.
- [ ] **4.4** Refresh the `PixelForge.audio` umbrella exports, and update
      `docs/architecture/general.md` ("Audio" section now depends on Core and
      Containers), `README.md`, and any stale comments. *Verify:* only
      low-level miniaudio calls remain outside `extern/`.
- [ ] **4.5** Remove the Phase 0 scratch test; keep focused coverage for
      error translation, config conversion, engine lifetime, decoder
      success/failure, multi-source mixing, and callback error surfacing.
      *Verify:* full suite on clang debug/release, GCC debug, ASan, TSan.

### Phase 5 — Hardening and follow-ups

- [ ] **5.1** Device enumeration: `Context::playback_devices()` /
      `capture_devices()` returning stable IDs and names; test against the
      null backend. *Verify:* at least one playback device is reported.
- [ ] **5.2** Error observability: document which errors can be reported from
      the audio thread and add `poll_error()` assertions after a forced
      decoder failure. *Verify:* test that no exception escapes the callback.
- [ ] **5.3** Performance validation under `perf_val/audio/`: benchmark
      `Mixer::render` and `SPSCRingQueue` command throughput with useful
      workloads; compare before/after any optimization and report the method.
      *Verify:* optimized `perf_val` build and `ctest`.
- [ ] **5.4** Manual real-device smoke test checklist (device selection,
      start/stop, volume, no glitches) run outside CI, since CI has no audio
      hardware. *Verify:* checklist results recorded in the PR.

## Verification checklist for every phase

```sh
cmake --preset debug_validation
cmake --build --preset debug_validation --parallel
ctest --test-dir build/debug_validation --output-on-failure

cmake --preset gcc_debug_validation
cmake --build --preset gcc_debug_validation --parallel
ctest --test-dir build/gcc_debug_validation --output-on-failure

./tools/format.sh --check <changed files>
./tools/lint.sh --preset debug_validation <changed files>
./tools/cmake_lint.sh
```

Phases 3–4 additionally run `asan_validation` and `tsan_validation`; Phase 5.3
uses `perf_val`. Audio tests must pass with no output device present.
