# Combining Log Backends

## Problem

`Backend_c` only requires `void log(const Record&)`. A caller that wants to
emit a record to several backends must call `log()` on each one. Formatting
backends such as `ConsoleBackend` perform their formatting inside `log()`,
so a record that no backend will emit still pays the formatting cost, and
there is no single place to centralise level filtering.

## Proposed API

### Per-backend level threshold

`ConsoleBackend` gains an instance member:

```cpp
Level min_level{Level::TRACE};
```

`log()` returns immediately when `record.level < min_level`, before any
formatting work. Backends that do not format (for example the fast binary
backend) may adopt the same member for consistency but are not required to.

### Combined backend

`pf::log::CombinedBackend<Backends...>` is itself a `Backend_c` and holds
its backends by reference:

```cpp
ConsoleBackend console_a;
console_a.min_level = Level::ERROR;
ConsoleBackend console_b;

pf::log::CombinedBackend combined(console_a, console_b);
combined.log(record);   // formats only for backends that will emit
```

Before invoking `backend.log(record)`, `CombinedBackend` checks, in order:

1. `backend.min_level` (instance member) if present;
2. `Backend::min_level` (static member) if present;
3. `backend.min_level()` / `Backend::min_level()` if present.

Backends exposing none of these are always invoked. This keeps the combined
backend generic: it works with `ConsoleBackend`, the fast `Logger`, or any
user backend, while still avoiding formatting for filtered console backends.

## Notes

- Backends are stored by reference, so non-movable types such as the fast
  `Logger` can be aggregated without copying.
- `CombinedBackend` is non-copyable and non-movable, matching the lifetime
  expectations of the backends it references.
- Level filtering is cooperative: a backend that formats internally but does
  not expose `min_level` cannot be skipped by the combined backend.
