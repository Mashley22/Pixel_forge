# PixelForge

Early-stage (v0.0.1) C++26 engine/library project built on **C++ named modules**: public APIs are modules (`.cppm`), not headers. Code lives in the `pf` namespace, with `pf::mem`, `pf::log`, `pf::adapters`, etc. for subsystems.

## Requirements

- CMake ≥ 3.28 (C++26 modules support)
- Ninja
- A compiler with C++26 named-module support — clang by default (`base` presets), gcc variants also provided
- Submodules fetched with `git submodule update --init` (`extern/catch2`, `extern/volk`, `extern/miniaudio`; `extern/benchpp` is a personal fork)

## Building & testing

Tests and performance validations are only built by the dedicated presets — plain builds skip `validation/` and `perf_val/` entirely.

```sh
# configure + build + test (clang, Debug, Catch2 tests ON)
cmake --preset debug_validation
cmake --build --preset debug_validation
ctest --test-dir build/debug_validation
```

CMake options (`options/*.cmake`):

- `PIXELFORGE_TEST` — build the unit tests (`validation/`)
- `PIXELFORGE_REQUIRE_THROWS_ON_FAILURE` — make `pf::require` throw on failure; defaults to `PIXELFORGE_TEST` in non-Release builds and `OFF` in Release builds, unless explicitly overridden with `-DPIXELFORGE_REQUIRE_THROWS_ON_FAILURE=ON/OFF`
- `PIXELFORGE_GPU_TEST` — build the GPU (Vulkan) layer and its validation tests; **on by default** and requires the Vulkan SDK headers at configure time (pass `-DPIXELFORGE_GPU_TEST=OFF` to skip); the GPU tests `SKIP()` when no Vulkan loader or device is present
- `PIXELFORGE_GPU_VALIDATION_LAYERS` — `VK_LAYER_KHRONOS_validation`: `ON` requires the layer, `OFF` disables it, unset enables it optionally in Debug builds
- `PIXELFORGE_AUDIO_TEST` — build the audio (miniaudio) layer and its validation tests; **on by default**; the audio tests run without an output device
- `PIXELFORGE_PERF_VAL` — build the performance validations (`perf_val/`); implies `PIXELFORGE_TEST`, and is a `FATAL_ERROR` unless aggressive optimisations are on
- `PIXELFORGE_AGGRESSIVE_OPTIMISATIONS` — `-O3` with LTO/IPO when supported
- `PIXELFORGE_SANITIZE_ADDRESS` — build with AddressSanitizer and UndefinedBehaviorSanitizer (`asan_validation` preset)
- `PIXELFORGE_SANITIZE_THREAD` — build with ThreadSanitizer (`tsan_validation` preset); mutually exclusive with AddressSanitizer

## Lint & format

`.clang-format` and `.clang-tidy` configs live at the repo root; style follows the repo's dominant conventions (2-space indent, `AlwaysBreakAfterReturnType`, namespaces not indented).

```sh
./tools/format.sh            # check-only (--dry-run --Werror); use --fix to format in place
./tools/lint.sh              # run-clang-tidy over all tracked sources; needs perf_val configured
clang-format -i <file>       # format a single file
clang-tidy -p build/perf_val <file>
```

## License

MPL 2.0 — see [LICENSE](LICENSE).
