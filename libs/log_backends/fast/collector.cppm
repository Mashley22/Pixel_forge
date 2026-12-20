module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:collector;

import PixelForge.containers;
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
struct CollectorQueueResource {
  mem::ConcurrentPoolArena pool{};

  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return pool.is_null();
  }

  [[nodiscard]] Buffer
  allocate(std::size_t size,
           std::size_t alignment = alignof(std::max_align_t)) PF_NOEXCEPT {
    return pool.allocate(size, alignment);
  }

  void
  deallocate(const Buffer& buffer) PF_NOEXCEPT;

  [[nodiscard]] bool
  was_allocated_from(const Buffer& buffer) const PF_NOEXCEPT;
};

export class Collector {

public:
  using size_type = std::size_t;

  static constexpr size_type block_count =
      PIXELFORGE_FAST_LOG_BACKEND_COLLECTOR_BLOCK_COUNT;
  static_assert(std::has_single_bit(block_count),
                "the collector block count must be a power of two");

  using alloc_func = std::byte* (*)(size_type size, size_type alignment);
  using dealloc_func = void (*)(const Buffer&);

  Collector(const alloc_func& allocate, const dealloc_func& deallocate) {
    PF_REQUIRE_ASSUME(m_queue.resource().is_null() && g_deallocator == nullptr);
    PF_REQUIRE(allocate != nullptr && deallocate != nullptr,
               "Collector: alloc_func and dealloc_func must not be null");
    if (allocate == nullptr || deallocate == nullptr) throw CollectorError{};

    g_deallocator = deallocate;

    constexpr size_type storage_size = block_count * block_size;
    std::byte* buf = nullptr;
    try {
      buf = allocate(storage_size, alignof(Payload));
    } catch (...) {
      g_deallocator = nullptr;
      throw;
    }

    if (buf == nullptr) {
      g_deallocator = nullptr;
      throw CollectorError{};
    }

    if (pointer_cast<std::uintptr_t>(buf) % alignof(Payload) != 0) {
      deallocate(Buffer{.data = buf, .size = storage_size});
      g_deallocator = nullptr;
      PF_REQUIRE(false, "Collector: alloc_func returned a misaligned buffer");
      throw CollectorError{};
    }

    g_buf = buf;

    const mem::ConcurrentPoolArena::CreateParams params = {
        .buffer = {.data = g_buf, .size = storage_size},
        .block_size = block_size,
        .block_count = block_count,
        .alignment = alignof(Payload)};

    try {
      m_queue.resource().pool = mem::ConcurrentPoolArena(params);
      g_collector_pool = &m_queue.resource().pool;
    } catch (...) {
      deallocate(Buffer{.data = g_buf, .size = storage_size});
      g_buf = nullptr;
      g_deallocator = nullptr;
      throw;
    }
  }

  PF_DELETE_COPY_CONSTRUCTOR(Collector);
  PF_DELETE_MOVE_CONSTRUCTOR(Collector);

  // NOLINTNEXTLINE(bugprone-exception-escape)
  ~Collector() PF_NOEXCEPT {
    m_queue.clear();
    g_collector_pool = nullptr;
    if (g_buf == nullptr) return;

    {
      [[maybe_unused]] const mem::ConcurrentPoolArena released =
          std::move(m_queue.resource().pool);
    }
    const dealloc_func deallocator = std::exchange(g_deallocator, nullptr);
    std::byte* buf = std::exchange(g_buf, nullptr);
    if (deallocator != nullptr) {
      deallocator(Buffer{.data = buf, .size = block_size * block_count});
    }
  }

  [[nodiscard]] static Buffer
  allocate() PF_NOEXCEPT {
    return m_queue.resource().pool.allocate();
  }

  static void
  deallocate(const Buffer& buf) PF_NOEXCEPT {
    m_queue.resource().deallocate(buf);
  }

  static bool
  is_known_block(const Buffer& buffer) PF_NOEXCEPT;

  static void
  route_deallocate(const Buffer& buffer) PF_NOEXCEPT;

  template <typename Source>
  static auto&
  queue_of_(Source& source) PF_NOEXCEPT {
    if constexpr (requires { source.queue(); }) {
      return source.queue();
    } else {
      return source;
    }
  }

  /**
   * @brief Pops a single block from @p source's logger queue and pushes it
   *        into the collector queue
   *
   * @returns true when a block was transferred, false when the source was empty
   *          or the collector queue could not accept it
   */
  template <typename Source>
  static bool
  try_collect_one(Source& source) PF_NOEXCEPT {
    auto& q = queue_of_(source);
    auto popped = q.try_pop();
    if (!popped) return false;
    return m_queue.try_push(std::move(*popped));
  }

  template <typename Source>
  static void
  collect(Source& source) {
    PF_REQUIRE(try_collect_one(source),
               "Collector: collect failed (source empty or collector full)");
  }

  template <typename Source>
  static bool
  try_pop_from(Source& source) PF_NOEXCEPT {
    return try_collect_one(source);
  }

  template <typename Source>
  static void
  pop_from(Source& source) {
    collect(source);
  }

  /**
   * @brief Transfers every available block from @p source into the collector
   *
   * @returns the number of blocks transferred
   */
  template <typename Source>
  static std::size_t
  try_transfer(Source& source) PF_NOEXCEPT {
    std::size_t count = 0;
    while (try_collect_one(source))
      ++count;
    return count;
  }

  template <typename Source>
  static void
  transfer(Source& source) PF_NOEXCEPT {
    static_cast<void>(try_transfer(source));
  }

  template <typename Source>
  static void
  drain(Source& source) PF_NOEXCEPT {
    transfer(source);
  }

  template <typename Source>
  static void
  drain_all(Source& source) PF_NOEXCEPT {
    drain(source);
  }

private:
  inline static mem::ConcurrentPoolArena* g_collector_pool{nullptr};
  inline static std::byte* g_buf{nullptr};
  inline static dealloc_func g_deallocator{nullptr};
  inline static containers::LLQueue<Block, CollectorQueueResource> m_queue{};
};

bool
Collector::is_known_block(const Buffer& buffer) PF_NOEXCEPT {
  return g_collector_pool != nullptr && g_collector_pool->was_allocated_from(buffer);
}

void
Collector::route_deallocate(const Buffer& buffer) PF_NOEXCEPT {
  if (g_collector_pool != nullptr && g_collector_pool->was_allocated_from(buffer)) {
    g_collector_pool->deallocate(buffer);
  }
}

void
CollectorQueueResource::deallocate(const Buffer& buffer) PF_NOEXCEPT {
  Collector::route_deallocate(buffer);
}

bool
CollectorQueueResource::was_allocated_from(const Buffer& buffer) const PF_NOEXCEPT {
  return Collector::is_known_block(buffer);
}

}
