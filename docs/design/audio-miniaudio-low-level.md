# Audio: miniaudio low-level integration

## Current state

`extern/miniaudio` is vendored as a submodule (0.11.x), gated by
`PIXELFORGE_AUDIO_TEST`, and compiled into the `miniaudio` static target.
`PixelForge.audio` now wraps miniaudio's **low-level** API: `ma_context`,
`ma_device`, and `ma_decoder`. `AudioError` translates `ma_result` in
`libs/audio/modules/types.cppm`; `Engine`/`Sound` keep their public names.
Audio tests run headlessly through `EngineConfig::no_device`.

## Goal and scope

Replace the high-level wrappers with a thin C++ layer over miniaudio's
**low-level** API: `ma_context`, `ma_device`, `ma_decoder`, and the device
data callback. Audio remains an optional layer depending on Core and
Containers
(`docs/architecture/general.md`); no reverse dependency is introduced.

In scope for this roadmap: playback, decoding (file and memory), looping,
seeking, per-source gain, mixing several sources, device selection and
enumeration, format conversion, and headless tests.

Deferred: capture, spatialization/3D audio, filters/effects, visualisation,
and wiring PF allocators into miniaudio.

### Decisions

1. **Replace, not coexist.** `ma_engine` / `ma_sound` are removed once the
   low-level façade is ready; the public `pf::audio::Engine` / `Sound` names
   stay the same.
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
  allocations, no logging, and no blocking locks in that path (only a
  try-lock guard on command draining). Decoder reads/seeks
  are bounded file I/O. Failures are recorded as `ma_result` in atomics
  and observed from the control thread. No device notification callback
  is wired yet.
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
  callback. `MA_AT_END` is treated as a normal end-of-source condition.
- Every task keeps the debug and release test suites green; no task lands a
  build with an API half-migrated.

### Error reporting shape

Control-thread calls (`ma_context_init`, `ma_device_init` / `start` / `stop`,
`ma_decoder_init*`, converter init, enumeration) keep throwing through the
existing `throw_on_failure` / `AudioError`. `MA_NOT_IMPLEMENTED` from
`ma_device_set_master_volume` is a documented no-op rather than a failure.

The device data and notification callbacks return `void`: they cannot throw
or report a result directly. The `Engine`-owned `Mixer` therefore holds
`std::atomic<ma_result> m_error{MA_SUCCESS}`. Callback failures
(`ma_decoder_read_pcm_frames`, decoder seeks, and a command-ring overflow
mapped to `MA_BUSY`, all recorded on the control thread too) are published
with a first-error-wins compare-exchange and
release ordering. `MA_AT_END` is a normal end-of-source condition, not an
error. `Engine::poll_error()` consumes the result with an acquire-exchange
back to `MA_SUCCESS`; a `check_error()` helper can turn it into an
`AudioError` on the control thread.

One atomic keeps the callback path allocation-free and avoids torn
multi-field state; later failures are usually consequences of the first one.
If source identity or frame position is needed later, publish those in
separate atomics before publishing the result. `Engine` uninitializes the
device before destroying callback state.

## Roadmap

Each phase is one small PR (or a couple of commits) and is independently
reviewable. Phases 1–3 are additive; Phase 4 removes the old implementation.

### Phase 0 — Groundwork (no public API change)

- [x] **0.1** Recorded the decisions above (replacement, own containers,
      no allocator work). `docs/architecture/general.md` is updated in Phase 4.4
      when the dependency actually exists.
- [x] **0.2** Add a throwaway validation case that drives `ma_context` with
      an explicit `ma_backend_null` backend and a raw `ma_device` whose data
      callback increments an atomic frame counter. This establishes the
      headless harness without any PF wrapper. *Files:* `validation/audio/`.
      *Verify:* test passes on clang and GCC with no audio hardware.
- [x] **0.3** Ratified the error-reporting shape below, including
      `MA_NOT_IMPLEMENTED` as a soft failure for master volume. *Verify:* a
      `poll_error()` test in Phase 3.

### Phase 1 — Context and device wrappers

- [x] **1.1** Add `libs/audio/modules/context.cppm`: `ContextConfig`
      (explicit backend list, null-backend mode) and RAII `Context` over
      `ma_context_init` / `ma_context_uninit`, using `throw_on_failure`.
      Export from `PixelForge.audio:context`. *Verify:* headless init/uninit
      test; native handle accessor.
- [x] **1.2** Add `libs/audio/modules/device.cppm`: `DeviceConfig` (format,
      channels, sample rate, period, user data, callbacks) and RAII `Device`
      over `ma_device_init` / `ma_device_start` / `ma_device_stop` /
      `ma_device_uninit`. The caller's callback and user data are passed
      straight to miniaudio; a null callback is replaced by a private no-op
      so starting a device is always safe. Phase 4 passes an `Engine` static
      handler plus `this` through the same config.
      *Verify:* `is_started`, `sample_rate`, `channels` accessors tested with
      the null device; start/stop/uninit in that order.
- [x] **1.3** Cover master volume via `ma_device_set_master_volume` /
      `ma_device_get_master_volume`, accepting a documented soft-failure
      result where the backend does not implement it. *Verify:* test allowing
      both success and the agreed soft-failure code.
- [x] **1.4** Register the new partitions in `libs/audio/CMakeLists.txt` and
      add `validation/audio/test_context.cpp`, `test_device.cpp`.
      *Verify:* `debug_validation`, `gcc_debug_validation`, format and lint.

### Phase 2 — PCM sources (no audio thread involved)

- [x] **2.1** Add `libs/audio/modules/decoder.cppm`: `PcmFormat` mirroring
      `ma_format`, `DecoderConfig` (requested output format/channels/rate),
      and RAII `Decoder` over `ma_decoder_init_file` / `ma_decoder_init_memory`
      / `ma_decoder_read_pcm_frames` / `ma_decoder_seek_to_pcm_frame` /
      `ma_decoder_uninit`. Expose `length` and `cursor`.
      Configure decoder output to the device format so miniaudio handles
      per-source conversion. *Verify:* decode the existing WAV fixture to
      interleaved f32, check frame count, cursor movement, seek, and
      `MA_AT_END`; missing file still yields `AudioError`.
- [ ] **2.2** Add an owning in-memory PCM source over `ma_audio_buffer`
      (and `ma_audio_buffer_ref` for non-owning data) for synthesized tones
      and deterministic tests. *Verify:* generate a sine buffer and read it
      back frame-for-frame.

      *Status:* deferred — file decoding is sufficient for Engine/Sound.
- [x] **2.3** Implement a `Mixer` with a fixed voice pool that sums decoded
      sources into a caller-provided buffer. Decoders are used directly; no
      separate `Source` type is needed. Rendering is callable from tests.
      *Verify:* deterministic single- and two-voice render tests.
- [x] **2.4** Register partitions and add `validation/audio/test_decoder.cpp`,
      `test_mixer.cpp`. *Verify:* clang + GCC debug suites.

### Phase 3 — Real-time data path

- [x] **3.1** Implement a preallocated command ring using
      `pf::adapters::SPSCRingQueue<Command>` (Play / Stop / SetGain / Seek)
      with caller-provided `ObjectStorage<Command>` from raw byte storage
      owned by `Mixer`: power of two capacity, storage outliving the queue,
      `try_push` / `try_pop`
      only. If more than one control thread can enqueue, switch to
      `pf::adapters::MPSCRingQueue` instead. Add `PixelForge_containers` to
      the `PixelForge_audio` link interface. *Verify:* command overflow
      test plus deterministic render/command tests.
- [x] **3.2** Wire `Device`'s data callback to the mixer: zero the output
      buffer, drain commands, render frames, convert/store callback errors
      in atomics, and never throw. Handle end-of-source by looping or
      marking the source finished. *Verify:* deterministic `render()` output
      test; null-backend callback advances a frame counter.
- [x] **3.3** Add a lifecycle test that starts the device, calls `start()`
      again while running, mutates source gain/loop/seek, destroys and
      recreates sounds, then stops the device.
      *Verify:* `tsan_validation` and `asan_validation` audio tests pass;
      no data races or leaks reported.
- [x] **3.4** Decide whether format conversion needs `ma_data_converter`
      beyond the decoder's built-in conversion; add a converter with
      preallocated heap only if mixing requires it (still no PF allocator
      integration). *Verify:* test a 16-bit/44.1 kHz source against an
      f32/48 kHz device and assert correct output.

### Phase 4 — Façade migration

- [x] **4.1** Rewrite `libs/audio/modules/engine.cppm` so `Engine` owns
      `Context` + `Device` + `Mixer`: `EngineConfig` selects backend(s),
      device format/rate, and period; expose `start`, `stop`, `set_volume`,
      `volume`, `sample_rate`, `channels`, `poll_error`, and native handles.
      Keep the public names stable. *Verify:* ported engine tests.
- [x] **4.2** Rewrite `Sound` so it owns a `Decoder` + gain/loop/playing
      state: `Sound(Engine&, path, ...)`, `start`, `stop`, `seek`, `set_looping`,
      `set_volume`, `is_playing`, with `PF_LIFETIMEBOUND` on the engine
      reference. Keep it non-copyable/non-movable for now. *Verify:* ported
      sound tests, including the WAV fixture.
- [x] **4.3** Replace high-level-only types: `SoundFlag`/`to_native` currently
      mirror `MA_SOUND_FLAG_*`; remove them or remap to decoder flags, and
      update `test_types.cpp` accordingly.
- [x] **4.4** Remove all `ma_engine` / `ma_sound` calls, refresh the
      `PixelForge.audio` umbrella exports, and update
      `docs/architecture/general.md` ("Audio" section now depends on Core and
      Containers), `README.md`, and any stale comments. *Verify:* no
      `ma_engine`/`ma_sound` references remain outside `extern/`.
- [x] **4.5** Keep focused coverage for
      error translation, flags/config conversion, engine lifetime, decoder
      success/failure, multi-source mixing, and callback error surfacing.
      *Verify:* full suite on clang debug/release, GCC debug, ASan, TSan.

      *Note:* the Phase 0 null-backend smoke test is kept as a useful harness.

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
