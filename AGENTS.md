# PixelForge agent guide

## Read first

- [README](README.md): project overview and prerequisites.
- [Architecture](docs/architecture/general.md): subsystem layers and allowed dependency directions. Preserve these boundaries when adding imports or CMake link dependencies.
- [Container architecture](docs/architecture/containers.md): containers use caller-provided storage rather than owning allocators.
- [Conventions](docs/conventions.md): macro/template/concept naming, internal requirements, and warning policy.
- [CI workflow](.github/workflows/tests.yml): the compiler/build matrix and checks run for pull requests.

The current CMake files, presets, and scripts are authoritative if older prose documentation disagrees with them. In particular, `CMakeLists.txt` currently requires C++26, the helper scripts are in `tools/`, and performance validations are in `perf_val/`.

## Comments and docs

Comments and docs only where neccessary and not easily deduciple from the code. They should be brief to the point and only convey the neccessary information.

## Repository map

- `libs/`: public C++ named-module APIs (`.cppm`), split into `core`, `containers`, `mem`, `job_system`, `log`, and `log_backends` targets.
- `validation/`: Catch2 unit tests, mirroring the library layout.
- `perf_val/`: Catch2/benchpp performance validations.
- `cmake/`, `options/`, and the per-directory `CMakeLists.txt`: module registration, target wiring, and build options.
- `tools/`: formatting, C++ linting, and CMake linting scripts.
- `extern/`: Catch2 and benchpp submodules. Do not patch vendored code to work around project issues.
- `build/`: generated preset build trees; do not edit.

## Build and test

Use CMake 3.28 or newer, Ninja, and a compiler with C++26 named-module support. Clang is the default; GCC validation presets are also available. Initialize submodules before the first build:

```sh
git submodule update --init --recursive
cmake --preset debug_validation
cmake --build --preset debug_validation --parallel
ctest --test-dir build/debug_validation --output-on-failure
```

Use `release_validation` for an optimized test build. CI runs both debug and release validation presets with Clang and GCC; see `CMakePresets.json` for exact preset names. Plain builds do not include tests or performance validations.

For changes that affect performance, run the relevant optimized performance validation as well as correctness tests:

```sh
cmake --preset perf_val
cmake --build --preset perf_val --parallel
ctest --test-dir build/perf_val --output-on-failure
```

The `perf_val` preset enables the aggressive optimizations required by `PIXELFORGE_PERF_VAL`. Treat timing results as environment-dependent; compare representative before/after runs when making performance claims.

## Code documentation

- Prefer self-descriptive code: clear names, small functions, and expressive types. Leave as few comments as possible.
- Reserve comments for non-obvious rationale, invariants, safety/ownership contracts, and external constraints; do not restate what the code does.

## Making changes

- Keep changes focused and follow the architecture documents rather than introducing reverse or cross-layer dependencies.
- Public APIs are named modules, not new header-only interfaces. Register module files with the existing `target_cxx_modules_public`/`target_cxx_modules_private` helpers and export intended public partitions from the appropriate umbrella module.
- Follow nearby import/include, namespace, error-policy, and module-partition patterns. Project code uses the `pf` namespace and nested subsystem namespaces.
- Write self-descriptive code and minimize comments: prefer clear names, small functions, and expressive types so the code explains itself; reserve comments for non-obvious intent, invariants, or rationale that the code cannot convey.
- Follow [the conventions document](docs/conventions.md) and `.clang-format`; do not replace `pf::require`/`PF_REQUIRE` with `assert`.
- Keep library and test code warning-clean. Validation builds enable the strict warning set in `cmake/utils.cmake`, including warnings as errors; fix the underlying issue instead of adding broad suppressions.
- Add focused Catch2 tests under the matching `validation/` directory and register sources/targets through the existing CMake helpers. Cover affected boundary conditions, object lifetimes, and failure behavior; add concurrency coverage when synchronization semantics change.
- Preserve ownership, storage-lifetime, alignment, capacity, and thread-safety contracts. Do not introduce undefined behavior or data races for performance.
- Avoid generated-file edits, unrelated formatting, and speculative rewrites.

## Quality checks

From the repository root:

```sh
./tools/format.sh --fix                 # format tracked C++ sources
./tools/format.sh --check <file>...     # check selected files
./tools/lint.sh --preset perf_val <file>...
./tools/cmake_lint.sh                   # requires cmakelint
```

`tools/lint.sh` needs the selected preset's `compile_commands.json`; configure that preset first. Run it without file arguments for the full tracked-source lint. Use `clang-format -i <file>` for a single file if preferred.

Before finishing a code change, build and run the affected tests with `--output-on-failure`, check formatting, and run relevant lint/performance checks when available. Clearly report any checks that could not be run.
