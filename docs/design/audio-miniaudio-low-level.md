# Audio: miniaudio low-level integration

## Current state

`extern/miniaudio` is vendored as a submodule (0.11.x), gated by
`PIXELFORGE_AUDIO_TEST`, and compiled into the `miniaudio` static target.
`PixelForge.audio` wraps miniaudio's **low-level** API: `ma_context`,
`ma_device`, and `ma_decoder`, with `MiniaudioError` translating `ma_result`
in `libs/audio/modules/types.cppm`. Native miniaudio's `ma_format` and
`ma_backend` are vendored as `PcmFormat::Type` (U8, S16, S32, F32 — S24 is
deliberately excluded) and `Backend` with `to_native` / `from_native`
conversions; `PcmFormat` bundles a `Type` with `channels` and `sample_rate`.
The device callback and its opaque handle are vendored as `DataCallback` and
`DeviceHandle`. `ma_result` stays native.

`PcmSampleType<TFormat>` / `pcm_sample_t<TFormat>` map a sample format to its
compile-time storage type; `PcmFrame<TFormat, TChannels>` holds one interleaved
frame with raw PCM layout. `Decoder::read_pcm_frames` takes a
`std::span<PcmFrame<TFormat, TChannels>, TExtent>`, rejects mismatched formats
or channel counts with `MA_INVALID_ARGS`, and resolves an unspecified output
format (`Unknown` / 0 channels) from `ma_decoder_get_data_format` at
construction. `Device` sets `noClip = true`, so mixing clips manually.
`PixelForge.audio:mix` provides `constexpr` same-format `mix_into` (single
frame and span overloads), `apply_gain`, and `clip` helpers. The audio tests
run headlessly.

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
4. **One canonical mix format.** All voices and buses normalize to F32 at the
   device's *actual* `sample_rate` and `channels`. Decoders convert on read;
   short buffers are decoded at load time. `Device::sample_rate()` is the
   authority for converting wall-clock delays to frame counts.
5. **Typed frames, manual clipping, user-driven prebaking.** Mixing uses the
   `PixelForge.audio:mix` helpers on `PcmFrame`s; `Device` disables miniaudio's
   clipping (`noClip = true`), so every mix stage clamps explicitly. Callers
   may optionally prebake layered short sounds offline with `mix_into`;
   runtime bus sub-mixing is part of the design but implemented later.
6. **One unified voice pool, drop when full (observable).** A voice is a
   single type with two source flavors: a streaming `ma_decoder` (long
   sounds) or a decoded PCM span in Engine-owned storage (short sounds).
   All voices live in one fixed-capacity pool owned by `Engine`. When the
   pool is full the new trigger is dropped (no voice stealing) and a
   monotonic atomic dropped-trigger counter is incremented so drops are
   observable from the control thread rather than silent.
7. **Slots and generations, no object pointers.** `Engine` owns a
   control-side free-list of `SoundId{slot, generation}` values and the
   audio-thread-owned voice pool; `slot` selects the voice and `generation`
   invalidates stale handles when a slot is reused. No `Sound*` is stored
   anywhere: control-side `Sound` objects hold only `Engine&` and a
   `SoundId`, and the audio thread never reads control-side state — it only
   validates `id.generation` against its own slot from commands.
8. **Block-quantized scheduling now, sample-accurate later; completion via
   an atomic bitmap.** Commands are drained once at the start of each
   callback and voices start at callback frame 0 (0–1 period jitter). The
   `Play` command reserves a `start_frame` field (`0` = immediate) and
   `Engine` exposes an atomic frame clock so bounded-lookahead,
   sample-accurate starts can be added without reshaping the command ring
   or public API. Completion is a per-slot playing bitmap: the audio thread
   is the sole writer (set when a voice starts, cleared when it finishes),
   the control thread only reads, so stale generations cannot race slot
   reuse. `Sound::is_playing()` reads the bitmap (true within one callback
   period of `play()`). Finish notifications are deferred: `render()`
   already detects every completion, so a small audio → control event ring
   can be added later without reshaping anything (Phase 5).
9. **Engine owns short-sound PCM storage; loading fails loudly.** Short
   sounds are decoded at load time into fixed-capacity Engine-owned
   storage sized at construction; a load that exceeds the remaining
   capacity throws on the control thread through the existing
   `MiniaudioError` policy instead of being silently dropped. Storage is
   reclaimed when its voice is released and freed with the pool during
   teardown. Long voices stream from a `ma_decoder` on the audio thread, so
   their reads may block briefly on file I/O — an accepted trade-off
   (miniaudio's own engine layers stream the same way); keep the number of
   concurrently streaming voices small.

## Non-negotiable invariants

- The data callback runs on miniaudio's audio thread: no exceptions, no
  logging, and no blocking calls of our own in that path. Failures are
  recorded as `ma_result` in atomics and observed from the control thread.
  Long voices are the one accepted exception: their
  `ma_decoder_read_pcm_frames` reads perform file I/O and may block briefly
  (decision 9).
- `ma_decoder` is only touched by whichever thread owns it; handoff to the
  audio thread happens before the device starts, or through a preallocated
  `SPSCRingQueue` of trivially copyable commands.
- Only non-throwing container paths (`try_push` / `try_pop` with a trivial
  command type) are used in the callback; `PF_REQUIRE` checks and storage
  setup happen at construction on the control thread.
- Ownership order is `Context` → `Device` → `Sources`; destructors unwind in
  reverse. `Engine` uninitializes the device before destroying voice slots,
  the slot free-list, PCM storage, and caller-provided container storage.
  Types owning miniaudio state are non-copyable; references passed to
  constructors are `PF_LIFETIMEBOUND`. Caller-provided container storage
  must outlive the queue that borrows it.
- Control-side `Sound` objects own no audio-thread state: they hold only
  `Engine&` and a `SoundId`, and communicate through commands. A full voice
  pool drops the new trigger rather than stealing an active voice, and
  increments the dropped-trigger counter (decision 6).
- The command ring stays FIFO; no sorted pending queue is needed while
  scheduling is block-quantized. Future `start_frame` support is limited to a
  bounded lookahead window.
- `throw_on_failure` is called only from control-thread code, never from a
  callback. `MA_AT_END` is treated as a normal end-of-source condition.
- Every task keeps the debug and release test suites green; no task lands a
  build with an API half-migrated.

### Error reporting shape

Control-thread calls (`ma_context_init`, `ma_device_init` / `start` / `stop`,
`ma_decoder_init*`, converter init, enumeration) keep throwing through the
existing `throw_on_failure` / `MiniaudioError`. `MA_NOT_IMPLEMENTED` from
`ma_device_set_master_volume` is a documented no-op rather than a failure.

The device data and notification callbacks return `void`: they cannot throw
or report a result directly. Each `Engine` therefore owns
`std::atomic<ma_result> m_pending_error{MA_SUCCESS}`. Callback failures
(`ma_decoder_read_pcm_frames`, `ma_data_converter_process_pcm_frames`, a
command-ring overflow mapped to `MA_BUSY`, a device notification mapped to
`MA_UNAVAILABLE`) are published with a first-error-wins compare-exchange and
release ordering. `MA_AT_END` is a normal end-of-source condition, not an
error. `Engine::poll_error()` consumes the result with an acquire-exchange
back to `MA_SUCCESS`; a `check_error()` helper can turn it into a
`MiniaudioError` on the control thread.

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
- [x] **0.2** `validation/audio/test_low_level_smoke.cpp` drives a raw
      `ma_context` / `ma_device` with `ma_backend_null` and increments an
      atomic frame counter from the callback.
- [x] **0.3** Ratified the error-reporting shape below, including
      `MA_NOT_IMPLEMENTED` as a soft failure for master volume. `poll_error()`
      lands with `Engine` in Phase 3.

### Phase 1 — Context and device wrappers

- [x] **1.1** `libs/audio/modules/context.cppm`: `ContextConfig` (explicit
      backend list, null-backend mode) and RAII `Context` over
      `ma_context_init` / `ma_context_uninit`, using `throw_on_failure`.
- [x] **1.2** `libs/audio/modules/device.cppm`: `DeviceConfig` (`PcmFormat`,
      period, user data, callbacks) and RAII `Device` over `ma_device_init` /
      `ma_device_start` / `ma_device_stop` / `ma_device_uninit`.
      `Device::dispatch_data_` forwards miniaudio's callback with a
      `DeviceHandle`, frame count, and `user_data`; a null callback is
      replaced by a private no-op. `noClip = true` is set; Phase 4 passes an
      `Engine` static handler plus `this` through the same config.
- [x] **1.3** Master volume via `ma_device_set_master_volume` /
      `ma_device_get_master_volume`, accepting `MA_NOT_IMPLEMENTED` as a
      documented soft failure.
- [x] **1.4** Registered partitions in `libs/audio/CMakeLists.txt` and added
      `validation/audio/test_context.cpp`, `test_device.cpp`.

### Phase 2 — PCM types and sources (no audio thread involved)

- [x] **2.1** `libs/audio/modules/types.cppm`: `PcmFormat::Type` (U8, S16,
      S32, F32; no S24), `PcmSampleType` / `pcm_sample_t`,
      `sample_size_in_bytes`, `frame_size_in_bytes`, and
      `PcmFrame<TFormat, TChannels>` with raw interleaved layout.
      `validation/audio/test_types.cpp` verifies mappings, byte sizes against
      miniaudio, and that arrays of `PcmFrame` match flat sample arrays.
- [x] **2.2** `libs/audio/modules/decoder.cppm`: RAII `Decoder` over
      `ma_decoder_init_file` / `ma_decoder_init_memory`,
      `ma_decoder_read_pcm_frames` (typed `std::span<PcmFrame<...>>`,
      `std::expected<std::uint64_t, ma_result>`, format/channel validation),
      seek, length/cursor, and `ma_decoder_get_data_format` resolution for
      unspecified output formats. *Verify:* `validation/audio/test_decoder.cpp`.
- [x] **2.3** `libs/audio/modules/mix.cppm`: `constexpr` same-format
      `mix_into` (frame and span overloads), `apply_gain`, and `clip` on
      `PcmFrame`s, with integer accumulation in `double`, rounding around
      U8's 128 silence, and non-finite gains producing silence.
      *Verify:* `validation/audio/test_mix.cpp`.
- [x] **2.4** Registered `types`, `mix`, `context`, `device`, `decoder`
      partitions; clang + GCC debug suites green.

### Phase 3 — Real-time data path

- [x] **3.1** Define `SoundId{slot, generation}` and a preallocated command
      ring using `pf::adapters::SPSCRingQueue<Command>` with caller-provided
      `ObjectStorage<Command>` owned by `Engine`: power of two capacity,
      storage outliving the queue, `try_push` / `try_pop` only. Commands
      (LoadPcm / LoadDecoder / Play / Stop / SetGain / Seek / SetLooping /
      Release) form a tagged union carrying `SoundId`; the load commands
      transfer the voice source to Engine ownership (a decoder handle or an
      Engine-owned PCM span) and `Play` reserves a `start_frame` field
      (`0` = start at callback frame 0). If more than one control thread
      can enqueue, switch to `pf::adapters::MPSCRingQueue` instead. Add
      `PixelForge_containers` to the `PixelForge_audio` link interface.
      *Verify:* `validation/audio/test_commands.cpp` — single-threaded ring
      ordering and concurrent producer/consumer tests.
- [ ] **3.2** Add the audio-side fixed-capacity unified voice pool (one
      voice type: streaming `ma_decoder` or decoded PCM span, frame cursor,
      gain, loop flag, generation) and `Engine`'s control-side slot
      free-list. Wire `Device`'s data callback to a pure `render()`
      function: drain commands at callback start, validate `id.generation`
      against the slot, drop new triggers when the pool is full
      (incrementing the dropped-trigger atomic), sum active voices in
      canonical F32 with `mix_into` + `clip`, set/clear the slot's
      playing-bitmap bit on start and end-of-source, and record callback
      errors in atomics. Never throw.
      *Verify:* deterministic `render()` output test (streaming and span
      voices, clipping, drop-when-full), null-backend callback advances a
      frame counter and the bitmap reflects starts/finishes.
- [ ] **3.3** Add a lifecycle test that repeatedly starts/stops the device
      while the control thread acquires/releases slots and mutates gain and
      loop state; verify stale `SoundId`s are ignored and teardown order is
      `ma_device_uninit` → voice slots → free-list → PCM storage.
      *Verify:* `tsan_validation` and `asan_validation` audio tests pass; no
      data races or leaks.
- [ ] **3.4** Add `ma_data_converter` (if needed) with preallocated heap to
      normalize short buffers and long decoders to the canonical F32 device
      format; no PF allocator integration. *Verify:* test a 16-bit/44.1 kHz
      source against an f32/48 kHz device and assert correct output.

### Phase 4 — Façade

- [ ] **4.1** Add `libs/audio/modules/engine.cppm` so `Engine` owns `Context`,
      `Device`, the command ring, the voice pool, short-sound PCM storage,
      the playing bitmap, and the error/dropped-trigger atomics:
      `EngineConfig` selects backend(s), canonical format/rate, period,
      voice-pool capacity, and PCM storage size; expose `start`, `stop`,
      `set_volume`, `volume`, `sample_rate`, `channels`, `frame_position`
      (atomic frame clock), `poll_error`, `dropped_triggers`, and native
      handles. Provide a helper for callers who want to prebake layered
      short sounds offline using `mix_into`.
      *Verify:* engine tests, including prebake helper.
- [ ] **4.2** Add `Sound` as a control-thread handle owning only `Engine&`
      (`PF_LIFETIMEBOUND`) and a `SoundId`: constructor acquires a slot from
      the free-list, destructor releases it and bumps the generation; `play`,
      `stop`, `seek`, `set_looping`, `set_volume`, `is_playing` push commands
      (or read the bitmap). Construct from a file/memory source (streaming
      decoder transferred to Engine ownership) or from decoded PCM (copied
      into Engine-owned storage, throwing when full); non-copyable and
      non-movable. *Verify:* sound tests with the WAV fixture, including
      generation invalidation and storage-overflow failure.
- [ ] **4.3** Back `Sound::is_playing()` with the per-slot playing bitmap
      (audio-thread-written, control-thread-read); finish notifications are
      deferred to Phase 5. Keep `test_types.cpp` focused on types and
      result translation.
- [ ] **4.4** Refresh the `PixelForge.audio` umbrella exports, and update
      `docs/architecture/general.md` ("Audio" section now depends on Core and
      Containers), `README.md`, and any stale comments. *Verify:* only
      low-level miniaudio calls remain outside `extern/`.
- [ ] **4.5** Remove the Phase 0 scratch test; keep focused coverage for
      error translation, config conversion, engine lifetime, decoder
      success/failure, multi-source mixing, slot generation safety, and
      callback error surfacing. *Verify:* full suite on clang debug/release,
      GCC debug, ASan, TSan.

### Phase 5 — Hardening and follow-ups

- [x] **5.1** Device enumeration: `Context::playback_devices()` /
      `capture_devices()` take a caller-provided `std::span<DeviceInfo>` and
      return the number of devices found (an empty span queries the count;
      string views borrow miniaudio's arrays until the next enumeration
      call). *Verify:* `validation/audio/test_enumeration.cpp` against the
      null backend.
- [ ] **5.2** Error observability: document which errors can be reported from
      the audio thread and add `poll_error()` assertions after a forced
      decoder failure. *Verify:* test that no exception escapes the callback.
- [ ] **5.3** Performance validation under `perf_val/audio/`: benchmark
      `Mixer::render` and `SPSCRingQueue` command throughput with useful
      workloads; compare before/after any optimization and report the method.
      *Verify:* optimized `perf_val` build and `ctest`.
- [ ] **5.4** Runtime bus sub-mixing: bus scratch buffers for group gain,
      clipping, and ducking over dynamically active voices, then summed into
      the master output. *Verify:* group-gain/clipping tests; perf comparison.
- [ ] **5.5** Sample-accurate scheduling: interpret `Play::start_frame`
      against the atomic frame clock with a bounded lookahead window (control
      thread pushes only due-within-next-block commands; audio thread starts
      voices at a sample offset inside the callback). *Verify:* exact
      intra-batch spacing test.
- [ ] **5.6** Manual real-device smoke test checklist (device selection,
      start/stop, volume, no glitches) run outside CI, since CI has no audio
      hardware. *Verify:* checklist results recorded in the PR.
- [ ] **5.7** Finish notifications: a small preallocated SPSC event ring
      carrying `SoundFinished{slot, generation}`, fed where `render()`
      already detects completions, exposing completion callbacks or an
      event poll on the control thread. *Verify:* FIFO order across
      multiple concurrent finishes; stale generations ignored.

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
