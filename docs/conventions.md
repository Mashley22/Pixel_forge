# Conventions

- Macro prefixes: `PIXELFORGE_` for macros controlling compilation, `PF_` for all other macros; `T_` for template parameters, `_c` suffix for concepts.
- Assertions use the internal `pf::require` / `PF_REQUIRE` system, not `assert`: `require` throws on failure when `PIXELFORGE_REQUIRE_THROWS_ON_FAILURE` is enabled (by default in non-Release test builds) and uses the configured fail policy otherwise.
- Tests compile with `-Wall -Wextra -Wpedantic -Werror -Wconversion -Wshadow ...` — test and lib code must be warning-clean or the build fails.


- Code should be self-descriptive with minimal comments; reserve comments for non-obvious rationale, invariants, and safety contracts.
