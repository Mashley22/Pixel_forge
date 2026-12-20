module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:collector;

import PixelForge.containers;
import PixelForge.core;
import PixelForge.mem;
import :types;

namespace pf::log::fast_backend {

export class Logger;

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
  is_known_to(const Buffer& buffer) const PF_NOEXCEPT {
    return pool.is_known_to(buffer);
  }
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
    {
      const std::lock_guard<std::mutex> lock(m_loggers_mutex);
      m_loggers.clear();
    }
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

  static void
  register_logger(Logger* logger) PF_NOEXCEPT;

  static void
  unregister_logger(Logger* logger) PF_NOEXCEPT;

  /**
   * @brief Takes a single block from @p logger's queue into the collector
   *        queue, reusing its node when it came from the collector's allocator
   *
   * @returns true when a block was transferred, false when the logger queue was
   *          empty or the collector queue could not accept it
   */
  static bool
  try_collect_one(Logger& logger) PF_NOEXCEPT;

  /**
   * @brief Transfers every available block from all registered loggers into the
   *        collector queue
   *
   * @returns the number of blocks transferred
   */
  static std::size_t
  try_collect_all() PF_NOEXCEPT;

  /**
   * @brief Returns a job that requests collection of all available logger
   *        blocks when run
   */
  [[nodiscard]] static Job
  collect_job() PF_NOEXCEPT {
    return Job::craft([](const log::LoggerRef&) PF_NOEXCEPT {
      static_cast<void>(Collector::try_collect_all());
    });
  }

  /**
   * @brief Drains the collector queue and writes each block's payload region to
   *        a binary file
   *
   * @param path destination file path
   * @param truncate when true replace existing file contents, otherwise append
   *
   * @returns the number of blocks written
   */
  static std::size_t
  dump_to_file(std::string_view path, bool truncate = false);

private:
  inline static std::byte* g_buf{nullptr};
  inline static dealloc_func g_deallocator{nullptr};
  inline static containers::LLQueue<Block, CollectorQueueResource> m_queue{};
  inline static std::mutex m_loggers_mutex{};
  inline static std::vector<Logger*> m_loggers{};
};

bool
Collector::is_known_block(const Buffer& buffer) PF_NOEXCEPT {
  PF_REQUIRE(!m_queue.resource().is_null(), "Collector: no active collector");
  return m_queue.resource().is_known_to(buffer);
}

void
Collector::route_deallocate(const Buffer& buffer) PF_NOEXCEPT {
  PF_REQUIRE(!m_queue.resource().is_null(), "Collector: no active collector");
  PF_REQUIRE(m_queue.resource().is_known_to(buffer),
             "Collector: buffer was not allocated from the collector pool");
  m_queue.resource().pool.deallocate(buffer);
}

void
CollectorQueueResource::deallocate(const Buffer& buffer) PF_NOEXCEPT {
  Collector::route_deallocate(buffer);
}

void
Collector::register_logger(Logger* logger) PF_NOEXCEPT {
  PF_REQUIRE(logger != nullptr, "Collector: cannot register a null logger");
  const std::lock_guard<std::mutex> lock(m_loggers_mutex);
  m_loggers.push_back(logger);
}

void
Collector::unregister_logger(Logger* logger) PF_NOEXCEPT {
  const std::lock_guard<std::mutex> lock(m_loggers_mutex);
  for (std::size_t i = 0; i < m_loggers.size(); ++i) {
    if (m_loggers[i] == logger) {
      m_loggers[i] = m_loggers.back();
      m_loggers.pop_back();
      return;
    }
  }
}

std::size_t
Collector::try_collect_all() PF_NOEXCEPT {
  const std::lock_guard<std::mutex> lock(m_loggers_mutex);
  std::size_t count = 0;
  for (Logger* logger : m_loggers) {
    while (try_collect_one(*logger))
      ++count;
  }
  return count;
}

std::size_t
Collector::dump_to_file(std::string_view path, bool truncate) {
  std::ofstream file(std::string{path},
                     std::ios::binary | (truncate ? std::ios::trunc : std::ios::app));
  PF_REQUIRE(file.is_open(), "Collector: failed to open log dump file");
  PF_REQUIRE(!m_queue.resource().is_null(), "Collector: no active collector");

  const std::lock_guard<std::mutex> lock(m_loggers_mutex);
  std::size_t count = 0;
  while (auto block = m_queue.try_pop()) {
    const std::span<const std::byte> bytes = block->payload_bytes();
    file.write(pointer_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    PF_REQUIRE(file.good(), "Collector: failed to write log dump file");
    ++count;
  }
  return count;
}

}
