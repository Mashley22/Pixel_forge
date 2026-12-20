#!/usr/bin/env python3
"""Measure lazy-paging effects of anonymous mmap allocations.

Compares reservation cost (mmap) against first-touch read/write faults and
warm access, reporting minor faults and RSS growth per trial.
"""

from __future__ import annotations

import argparse
import ctypes
import os
from pathlib import Path
import resource
import statistics
import sys
import time

_PROT_READ = 0x1
_PROT_WRITE = 0x2
_MAP_PRIVATE = 0x02
_MAP_ANONYMOUS = 0x20
_MAP_FAILED = ctypes.c_void_p(-1).value
_PAGE_SIZE = os.sysconf("SC_PAGE_SIZE")

_libc = ctypes.CDLL(None, use_errno=True)
_libc.mmap.restype = ctypes.c_void_p
_libc.mmap.argtypes = [
    ctypes.c_void_p,
    ctypes.c_size_t,
    ctypes.c_int,
    ctypes.c_int,
    ctypes.c_int,
    ctypes.c_long,
]
_libc.munmap.restype = ctypes.c_int
_libc.munmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
_libc.memset.restype = ctypes.c_void_p
_libc.memset.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_size_t]
_libc.memchr.restype = ctypes.c_void_p
_libc.memchr.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_size_t]


def _mmap(size: int) -> int:
    addr = _libc.mmap(
        None,
        size,
        _PROT_READ | _PROT_WRITE,
        _MAP_PRIVATE | _MAP_ANONYMOUS,
        -1,
        0,
    )
    if addr is None or addr == _MAP_FAILED:
        err = ctypes.get_errno()
        raise OSError(err, os.strerror(err))
    return addr


def _munmap(addr: int, size: int) -> None:
    if _libc.munmap(addr, size) != 0:
        err = ctypes.get_errno()
        raise OSError(err, os.strerror(err))


def _minor_faults() -> int:
    return resource.getrusage(resource.RUSAGE_SELF).ru_minflt


def _rss_bytes() -> int:
    with open("/proc/self/statm", encoding="ascii") as statm:
        return int(statm.read().split()[1]) * _PAGE_SIZE


def _timed_ns(fn) -> tuple[int, object]:
    start = time.perf_counter_ns()
    result = fn()
    return time.perf_counter_ns() - start, result


def _trial(size: int, touch: str) -> dict[str, float]:
    faults_before = _minor_faults()
    rss_before = _rss_bytes()

    mmap_ns, addr = _timed_ns(lambda: _mmap(size))
    faults_after_mmap = _minor_faults()

    if touch == "write":
        first_ns, _ = _timed_ns(lambda: _libc.memset(addr, 0xA5, size))
        warm_ns, _ = _timed_ns(lambda: _libc.memset(addr, 0x5A, size))
    else:
        first_ns, first_sink = _timed_ns(lambda: _libc.memchr(addr, 0xA5, size))
        warm_ns, second_sink = _timed_ns(lambda: _libc.memchr(addr, 0x5A, size))
        if first_sink != second_sink:
            raise RuntimeError("unexpected memchr result")

    faults_after_touch = _minor_faults()
    rss_after_touch = _rss_bytes()
    _munmap(addr, size)

    pages = size // _PAGE_SIZE
    return {
        "mmap_ns": float(mmap_ns),
        "first_touch_ns": float(first_ns),
        "warm_ns": float(warm_ns),
        "fault_overhead_ns": float(first_ns - warm_ns),
        "first_touch_ns_per_page": first_ns / pages,
        "warm_ns_per_page": warm_ns / pages,
        "faults": float(faults_after_touch - faults_before),
        "faults_in_mmap": float(faults_after_mmap - faults_before),
        "rss_delta_bytes": float(rss_after_touch - rss_before),
    }


def _run_trials(
    size: int, touch: str, repetitions: int
) -> tuple[dict[str, float], list[dict[str, float]]]:
    trials = [_trial(size, touch) for _ in range(repetitions)]
    aggregate = {
        key: statistics.median(t[key] for t in trials) for key in trials[0]
    }
    return aggregate, trials


def _ms(ns: float) -> str:
    return f"{ns / 1e6:.3f}"


def _mib(value: float) -> str:
    return f"{value / (1024 * 1024):.1f}"


def _generate_graph(results: list[dict[str, object]], output: Path) -> None:
    import matplotlib.pyplot as plt

    sizes = sorted({int(row["size_mib"]) for row in results})
    touches = ("read", "write")
    by_key = {
        (int(row["size_mib"]), str(row["touch"])): row
        for row in results
    }
    series = (
        ("first_touch_ns", "cold (first touch)", "tab:red"),
        ("warm_ns", "warm", "tab:blue"),
    )

    fig, axes = plt.subplots(
        len(sizes),
        2,
        figsize=(11, max(2.8 * len(sizes), 4)),
        squeeze=False,
    )

    for row, size in enumerate(sizes):
        for col, touch in enumerate(touches):
            ax = axes[row][col]
            samples = by_key[(size, touch)]["samples"]
            values = {
                key: [sample[key] / 1e6 for sample in samples]
                for key, _, _ in series
            }
            lo = min(min(series_values) for series_values in values.values())
            hi = max(max(series_values) for series_values in values.values())
            bins = max(5, min(20, int((2 * len(samples)) ** 0.5 * 2)))

            for key, label, color in series:
                median = statistics.median(values[key])
                counts, edges, patches = ax.hist(
                    values[key],
                    bins=bins,
                    range=(lo, hi),
                    histtype="step",
                    color=color,
                )
                for patch in patches:
                    patch.set_visible(False)
                centers = [
                    (edges[i] + edges[i + 1]) / 2
                    for i in range(len(edges) - 1)
                ]
                ax.plot(
                    centers,
                    counts,
                    color=color,
                    marker="o",
                    markersize=3,
                    linewidth=1.5,
                    label=f"{label} (median {median:.3f} ms)",
                )
                ax.axvline(
                    median,
                    color=color,
                    linestyle=":",
                    linewidth=1.5,
                )

            ax.set_title(f"{size} MiB — {touch} timing distribution")
            ax.set_xlabel("Time (ms)")
            ax.set_ylabel("Trials")
            ax.grid(True, axis="y", alpha=0.3)
            ax.legend(fontsize=8)

    fig.suptitle("Lazy paging timing: cold vs warm")
    fig.tight_layout()
    fig.savefig(output, dpi=150)
    plt.show()
    plt.close(fig)

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--sizes-mib",
        default="1,16,64,256",
        help="comma-separated mapping sizes in MiB (default: 1,16,64,256)",
    )
    parser.add_argument(
        "--repetitions",
        type=int,
        default=20,
        help="trials per size and touch mode (default: 20)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=Path(__file__).with_name("lazy_paging_probe.png"),
        help="graph output path (.png, .svg, etc.; default: next to script)",
    )
    parser.add_argument(
        "--no-graph",
        action="store_true",
        help="skip graph generation",
    )
    args = parser.parse_args()

    if args.repetitions < 1:
        parser.error("--repetitions must be >= 1")

    sizes = [int(part) for part in args.sizes_mib.split(",") if part.strip()]
    if not sizes or any(size <= 0 for size in sizes):
        parser.error("--sizes-mib must contain positive integers")

    print(
        f"page_size={_PAGE_SIZE} repetitions={args.repetitions} "
        f"sizes_mib={','.join(str(size) for size in sizes)}"
    )
    print(
        "note: time columns are milliseconds; fault_overhead = first_touch - warm; "
        "rss_delta is measured after touching the mapping"
    )

    results: list[dict[str, object]] = []
    for size_mib in sizes:
        size = size_mib * 1024 * 1024
        for touch in ("read", "write"):
            result, samples = _run_trials(size, touch, args.repetitions)
            results.append(
                {
                    "size_mib": size_mib,
                    "touch": touch,
                    "result": result,
                    "samples": samples,
                }
            )
            print(
                f"size_mib={size_mib:4d} touch={touch:5s} "
                f"mmap_ms={_ms(result['mmap_ns']):>7s} "
                f"first_ms={_ms(result['first_touch_ns']):>8s} "
                f"warm_ms={_ms(result['warm_ns']):>8s} "
                f"fault_overhead_ms={_ms(result['fault_overhead_ns']):>8s} "
                f"first_ns_page={result['first_touch_ns_per_page']:>8.1f} "
                f"warm_ns_page={result['warm_ns_per_page']:>7.1f} "
                f"minflt={result['faults']:>7.0f} "
                f"rss_delta_mib={_mib(result['rss_delta_bytes']):>6s}"
            )

    if not args.no_graph:
        _generate_graph(results, args.output)
        print(f"graph_written={args.output}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
