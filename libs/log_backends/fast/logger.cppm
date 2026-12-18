module;

#include <cstddef>
#include <cstdint>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:logger;

import PixelForge.core;
import PixelForge.mem;
import PixelForge.containers;
import :types;
import :collector;

namespace pf::log::fast_backend {

/**
 * @brief A per-thread logger instance. Empty for now: it only carries its
 *        own block allocator, which serves blocks from the logger's own
 *        pool and falls back to the collector's shared pool once that is
 *        exhausted
 *
 * @note Drop policy: logging never blocks the producer. On pool/queue
 *       exhaustion the affected record is dropped, counted via
 *       @ref records_dropped, and leaves a gap in the record stream
 *       (future: per-logger sequence number).
 */
export class Logger {
public:
  using size_type = std::size_t;

  /**
   * @brief The logger's block allocator. Blocks are served from the
   *        logger's own pool first, falling back to the collector's shared
   *        pool once the instance pool is exhausted; a block is returned to
   *        the pool it was allocated from.
   *
   *        Only blocks handed out by @ref allocate may be passed back to
   *        @ref deallocate, a block from any other source has no
   *        provenance to recover.
   */
  class Allocator {
  public:
    using size_type = std::size_t;

    PF_DELETE_COPY_CONSTRUCTOR(Allocator);

    Allocator(Allocator&&) = default;
    Allocator&
    operator=(Allocator&&) = default;

    ~Allocator() PF_NOEXCEPT = default;

    /**
     * @brief Allocates a block, from the logger's own pool first, from the
     *        collector's shared pool once it is exhausted, a null buffer
     *        once both are empty
     */
    [[nodiscard]] Buffer
    allocate(std::size_t size, std::size_t alignment) PF_NOEXCEPT {
      PF_REQUIRE(size == sizeof(Block));
      PF_REQUIRE(alignment == alignof(Block));
      const Buffer block = m_pool.allocate();
      if (!block.is_null()) {
        return block;
      }
      return Collector::allocate();
    }

    [[nodiscard]] Buffer
    allocate(std::size_t size) PF_NOEXCEPT {
      return allocate(size, alignof(Block));
    }

    /**
     * @brief Returns a block to the pool it was allocated from
     *
     * @note a block whose data lies in the logger's own pool storage is
     *       validated for exact provenance and rejected if malformed,
     *       never forwarded to the collector
     */
    void
    deallocate(const Buffer& block) PF_NOEXCEPT {
      PF_REQUIRE(!block.is_null(), "cannot deallocate a null block");
      if (allocated_from_local_pool(block)) {
        const std::uintptr_t offset = pointer_cast<std::uintptr_t>(block.data) -
                                      pointer_cast<std::uintptr_t>(m_pool.storage().data);
        PF_REQUIRE(block.size == block_size && offset % block_size == 0,
                   "a block from the logger's own pool must have the pool "
                   "block size and start at a block boundary");
        m_pool.deallocate(block);
        return;
      }
      // blocks outside the local pool are assumed collector-issued; exact
      // ownership (Collector::owns()) is deferred to the collector refactor,
      // so forwarding a foreign or another logger's block is a caller
      // contract violation
      Collector::deallocate(block);
    }

    Allocator(const Buffer& storage, size_type block_count)
      : m_pool(pool_params_(storage, block_count)) {}

  private:
    /**
     * @brief Validates the pool storage before the arena touches it and
     *        forwards it as the arena's creation params, the arena charges
     *        the rest of the caller contract (block_count a power of two,
     *        the storage sized and aligned for it)
     */
    [[nodiscard]] static mem::ConcurrentPoolArena::CreateParams
    pool_params_(const Buffer& storage, size_type block_count) {
      PF_REQUIRE(!storage.is_null(), "the logger pool storage is null");
      return {.buffer = storage,
              .block_size = block_size,
              .block_count = block_count,
              .alignment = alignof(Payload)};
    }

    /**
     * @brief Whether the block was allocated from the logger's own pool
     *        storage, the only provenance besides the collector's shared
     *        pool. range membership only: exact provenance (block size
     *        and block-aligned start) is validated in @ref deallocate
     */
    PF_PURE_FUNC [[nodiscard]]
    constexpr bool
    allocated_from_local_pool(const Buffer& block) const PF_NOEXCEPT {
      const std::uintptr_t first = pointer_cast<std::uintptr_t>(m_pool.storage().data);
      const std::uintptr_t last = first + m_pool.storage().size;
      const std::uintptr_t at = pointer_cast<std::uintptr_t>(block.data);
      return at >= first && at < last;
    }

    mem::ConcurrentPoolArena m_pool;
    Buffer m_pool_storage{};
  };

  /**
   * @brief The caller-provided storage backing the logger's own block pool,
   *        block_count * block_size bytes aligned to alignof(Payload)
   */
  struct CreateParams {
    Buffer storage;
    size_type block_count{};
  };

  PF_DELETE_COPY_CONSTRUCTOR(Logger);
  PF_DELETE_MOVE_CONSTRUCTOR(Logger);

  ~Logger() PF_NOEXCEPT = default;

  Logger(const CreateParams& params)
    : m_queue(Allocator(params.storage, params.block_count)) {}

  /**
   * @brief Number of records dropped due to pool/queue exhaustion
   */
  [[nodiscard]] std::size_t
  records_dropped() const PF_NOEXCEPT {
    return m_records_dropped;
  }

  /**
   * @brief Records that a record was dropped; called by log() on
   *        pool/queue exhaustion
   */
  void
  record_dropped() PF_NOEXCEPT {
    ++m_records_dropped;
  }

  /**
   * @brief The logger's outbound block queue
   */
  [[nodiscard]] containers::SPSCLLQueue<Block, Allocator>&
  queue() PF_NOEXCEPT {
    return m_queue;
  }

  [[nodiscard]] const containers::SPSCLLQueue<Block, Allocator>&
  queue() const PF_NOEXCEPT {
    return m_queue;
  }

private:
  containers::SPSCLLQueue<Block, Allocator> m_queue;
  std::size_t m_records_dropped{0};
};

}
