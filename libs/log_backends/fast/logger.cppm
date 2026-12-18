module;

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging.backends.fast:logger;

import PixelForge.core;
import PixelForge.mem;
import PixelForge.containers;
import PixelForge.logging;
import :types;
import :collector;

namespace pf::log::fast_backend {

/**
 * @brief A per-thread logger instance. log() appends records into the
 *        current block, served by the logger's own block allocator, and a
 *        sealed block is linked onto the logger's own queue as a node
 *        itself, ready for the collector to take over
 *
 * @note Drop policy: logging never blocks the producer. On pool exhaustion
 *       the affected record is dropped, counted once via
 *       @ref record_dropped, and leaves a gap in the record stream: its
 *       sequence number is consumed and already published fragments never
 *       see their last fragment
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

    // The block currently being appended to, stored in the queue resource
    // rather than in the Logger itself. Null until the first non-empty
    // record and while a sealed block is being replaced.
    Block* current{nullptr};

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

  // no flush: the current block is released to its pool and the records in
  // it are dropped, the queue is drained by the queue destructor
  // NOLINTNEXTLINE(bugprone-exception-escape)
  ~Logger() PF_NOEXCEPT { release_current_(); }

  Logger(const CreateParams& params)
    : m_queue(Allocator(params.storage, params.block_count)) {}

  /**
   * @brief Appends @p record to the current block, sealing and publishing
   *        blocks onto the logger's own queue as they fill; a record that
   *        cannot fit the remaining capacity is split across blocks
   *
   * An empty message is a no-op and consumes no sequence number.
   */
  void
  log(const Record& record) PF_NOEXCEPT {
    PF_REQUIRE(!record.msg.empty());

    const std::uint64_t seq = next_sequence();

    const char* pos = record.msg.data();
    size_type left = record.msg.size();
    bool first_fragment = true;

    while (left > 0) {
      Block*& current = m_queue.resource().current;
      if (current == nullptr && !acquire_current_()) {
        record_dropped();
        return;
      }

      const size_type capacity = current->max_remaining_payload_capacity();
      if (capacity == 0) {
        publish_current_();
        continue;
      }

      // a fragment larger than the capacity would be truncated by
      // add_record, so the record is split at the capacity instead
      const size_type chunk = std::min(left, capacity);
      Record fragment = record;
      fragment.msg = std::string_view{pos, chunk};
      const size_type written = current->add_record(
          fragment, seq, fragment_status_(first_fragment, chunk == left));
      // the fragment fits the measured capacity, add_record cannot reject it
      PF_REQUIRE_ASSUME(written == chunk);

      pos += chunk;
      left -= chunk;
      first_fragment = false;
    }
  }

  /**
   * @brief The block currently being appended to, null until the first
   *        non-empty record and while a sealed block is being replaced
   */
  [[nodiscard]] const Block*
  current_block() const PF_NOEXCEPT {
    return m_queue.resource().current;
  }

  /**
   * @brief The logger's own queue of sealed blocks, every linked node is
   *        the Block itself
   */
  [[nodiscard]] containers::SPSCLLQueue<Block, Allocator>&
  queue() PF_NOEXCEPT {
    return m_queue;
  }

  /**
   * @brief Number of records dropped due to pool exhaustion
   */
  [[nodiscard]] std::size_t
  records_dropped() const PF_NOEXCEPT {
    return m_records_dropped;
  }

  /**
   * @brief Records that a record was dropped; log() calls it once per
   *        dropped record, fragments already published stay queued
   */
  void
  record_dropped() PF_NOEXCEPT {
    ++m_records_dropped;
  }

  [[nodiscard]] const containers::SPSCLLQueue<Block, Allocator>&
  queue() const PF_NOEXCEPT {
    return m_queue;
  }

private:
  /**
   * @brief The status a payload gets: every payload is the current last one
   *        in its block, the fragment bits mark where the record's own
   *        fragments start and end
   */
  [[nodiscard]] static Header::Status
  fragment_status_(bool first_fragment, bool last_fragment) {
    unsigned bits = static_cast<unsigned>(
        pf::Flag<Header::Status>(Header::Status::LAST_IN_BLOCK).val());
    if (first_fragment) {
      bits |= pf::Flag<Header::Status>(Header::Status::FIRST_FRAGMENT).val();
    }
    if (last_fragment) {
      bits |= pf::Flag<Header::Status>(Header::Status::LAST_FRAGMENT).val();
    }
    // Status is a bitmask, the combinations are not enumerators, the
    // analyzer cannot know the out of range cast is the point
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    return static_cast<Header::Status>(bits);
  }

  /**
   * @brief Takes a block from the allocator and starts filling it
   *
   * @returns false when both the logger's own pool and the collector's
   *          shared pool are exhausted
   */
  [[nodiscard]] bool
  acquire_current_() PF_NOEXCEPT {
    const Buffer block = m_queue.resource().allocate(sizeof(Block), alignof(Block));
    if (block.is_null()) {
      return false;
    }
    m_queue.resource().current = std::construct_at(pointer_cast<Block*>(block.data));
    return true;
  }

  /**
   * @brief Links the sealed current block onto the queue as a node, the
   *        next record starts a fresh block
   */
  void
  publish_current_() PF_NOEXCEPT {
    Block* cur = m_queue.resource().current;
    m_queue.link(cur);
    m_queue.resource().current = nullptr;
  }

  void
  release_current_() PF_NOEXCEPT {
    Block* cur = m_queue.resource().current;
    if (cur == nullptr) {
      return;
    }
    const Buffer block = Buffer::from(pointer_cast<std::byte*>(cur), sizeof(Block));
    std::destroy_at(cur);
    m_queue.resource().current = nullptr;
    m_queue.resource().deallocate(block);
  }

  containers::SPSCLLQueue<Block, Allocator> m_queue;
  std::size_t m_records_dropped{0};
};

static_assert(Backend_c<Logger>, "Logger must satisfy Backend_c");

}
