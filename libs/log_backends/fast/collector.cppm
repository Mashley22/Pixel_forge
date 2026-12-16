module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:collector;

import PixelForge.core;
import PixelForge.mem;
import :types;

namespace pf::log::fast_backend {

/**
 * @brief Error thrown by Collector on allocation failure
 */
export class CollectorError : public pf::Exception {
public:
  CollectorError() : pf::Exception("Collector: allocation failed") {}

  explicit CollectorError(const char* msg) : pf::Exception(msg) {}

  explicit CollectorError(std::string_view msg) : pf::Exception(msg) {}
};

/**
 * @brief Owns the shared block pool handed out to loggers as a fallback
 *        once a logger's own pool is exhausted
 *
 * @note Lifetime: a Collector must outlive every Logger using it. A Logger
 *       holds a raw Collector* and dereferences it on allocation, so
 *       destroying the Collector first leaves the Logger dangling.
 *
 * @note Allocation contract: alloc_func(size, alignment) must return
 *       `size` usable bytes aligned to `alignment`. It may instead signal
 *       failure by returning nullptr, or by following the standard throwing
 *       allocation contract and letting CollectorError propagate. A null
 *       return is reported by the Collector as CollectorError.
 *       dealloc_func receives the exact Buffer that was allocated (the same
 *       pointer and the same size passed to alloc_func) and must release it;
 *       it is never called with a buffer that was not allocated this way.
 *       Both function pointers must be non-null, and dealloc_func must not
 *       throw: it is called from the PF_NOEXCEPT destructor and from the
 *       constructor's catch path. A misaligned buffer returned by
 *       alloc_func is freed via dealloc_func and then rejected (require
 *       failure, or CollectorError under non-terminating policies) and
 *       never reaches the arena.
 */
export class Collector {

public:
  using size_type = std::size_t;

  static constexpr size_type block_count =
      PIXELFORGE_FAST_LOG_BACKEND_COLLECTOR_BLOCK_COUNT;
  static_assert(std::has_single_bit(block_count),
                "the collector block count must be a power of two");

  using alloc_func = std::byte* (*)(size_type size, size_type alignment);
  using dealloc_func = void (*)(const Buffer&);

  Collector(const alloc_func& allocate, const dealloc_func& deallocate)
    : m_deallocator(deallocate) {
    PF_REQUIRE(allocate != nullptr && deallocate != nullptr,
               "Collector: alloc_func and dealloc_func must not be null");
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
    if (allocate == nullptr || deallocate == nullptr) throw CollectorError{};

    constexpr size_type storage_size = block_count * block_size;
    std::byte* buf = allocate(storage_size, alignof(Payload));

    // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
    if (buf == nullptr) throw CollectorError{};

    if (pointer_cast<std::uintptr_t>(buf) % alignof(Payload) != 0) {
      deallocate(Buffer{.data = buf, .size = storage_size});
      PF_REQUIRE(false, "Collector: alloc_func returned a misaligned buffer");
      // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
      throw CollectorError{};
    }

    m_buf = buf;

    const mem::ConcurrentPoolArena::CreateParams params = {
        .buffer = {.data = m_buf, .size = storage_size},
        .block_size = block_size,
        .block_count = block_count,
        .alignment = alignof(Payload)};

    try {
      m_arena = mem::ConcurrentPoolArena(params);
    } catch (...) {
      deallocate(Buffer{.data = m_buf, .size = storage_size});
      m_buf = nullptr;
      m_deallocator = nullptr;
      throw;
    }
  }

  PF_DELETE_COPY_CONSTRUCTOR(Collector);
  PF_DELETE_MOVE_CONSTRUCTOR(Collector);

  ~Collector() PF_NOEXCEPT {
    if (m_buf == nullptr) return;

    const dealloc_func deallocator = std::exchange(m_deallocator, nullptr);
    std::byte* buf = std::exchange(m_buf, nullptr);
    if (deallocator != nullptr) {
      deallocator(Buffer{.data = buf, .size = block_size * block_count});
    }
  }

  Buffer
  allocate() PF_NOEXCEPT {
    return m_arena.allocate();
  }

  void
  deallocate(const Buffer& buf) PF_NOEXCEPT {
    m_arena.deallocate(buf);
  }

private:
  mem::ConcurrentPoolArena m_arena{};
  std::byte* m_buf{nullptr};
  dealloc_func m_deallocator{nullptr};
};

}
