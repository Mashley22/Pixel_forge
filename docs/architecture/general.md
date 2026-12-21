# Architecture

## Layered Design

The library is organized into layers, each depending only on the layers below:

```
Core (including logging) → Containers/Mem Lower → Job system → Mem Upper
```

Audio is an independent optional layer above Core and Containers, wrapping miniaudio's low-level API behind named modules.

### Core
Foundational data structures and algorithms, plus the `pf::log` logging primitives (records, logger refs, backends, and jobs).

### Containers
[Data structures **without allocators**](containers.md)

### Mem
Pure memory management logic. Size calculations, alignment, pool metadata, reserve tracking. **No syscalls, no logging.** Depends on Core only.

### Job system
Job execution above Containers. Depends on Core (jobs, logging) and Containers (thread-safe queues).

### Logging
Observability facilities in Core. Traces operations and records metrics using only Core utilities.

### Audio
Optional layer exposing an `Engine`/`Sound` API backed by miniaudio's low-level API (`ma_context`, `ma_device`, `ma_decoder`). Depends on Core and Containers; the device callback renders decoded voices and receives commands through a lock-free ring.

### Alloc
Orchestration layer. Handles `commit`/`reserve`/flag management and **makes the actual syscalls** (e.g., `mmap`, `VirtualAlloc`). Depends on Core (including logging) and Mem Lower.

**Each layer depends only on the layers below it — never the reverse.**
