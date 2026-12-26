module;

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.mem:pool_arena;

import PixelForge.core;
import :align;
import PixelForge.containers;

namespace pf::mem {

export class ConcurrentPoolArena {
public:
  using size_type = std::size_t;
  constexpr ConcurrentPoolArena() PF_NOEXCEPT = default;

  /**
   * @brief An allocated block plus its index, so it can be returned to the
   *        pool by index, a null slot carries a null buffer and the null index
   */
  struct Slot {
    Buffer buffer;
    size_type block_idx{};
    [[nodiscard]] constexpr bool
    is_null() const PF_NOEXCEPT {
      return buffer.is_null();
    }
  };

  struct CreateParams {
    Buffer buffer;
    size_type block_size{};
    size_type block_count{};
    size_type alignment{0};
  };

  explicit ConcurrentPoolArena(const CreateParams& params) PF_NOEXCEPT
    : m_free_head(0),
      m_data(params.buffer.data),
      m_cap_mask(params.block_count - 1),
      m_alignment(std::max(params.alignment, alignof(size_type))),
      m_stride(std::max(align(params.block_size, alignment()), sizeof(size_type))),
      m_user_block_size(params.block_size) {
    PF_REQUIRE(std::has_single_bit(params.block_size));
    PF_REQUIRE(std::has_single_bit(params.block_count));
    // the head tag needs a bit above the index and generation fields to mark
    // a claim with
    PF_REQUIRE(params.block_count <= (size_type{1} << static_cast<size_type>(
                                          std::numeric_limits<size_type>::digits - 2)));
    PF_REQUIRE(pointer_cast<std::uintptr_t>(params.buffer.data) % alignment() == 0);
    PF_REQUIRE(params.buffer.size == params.block_count * m_stride);
    initialise_free_list();
  }

  ConcurrentPoolArena(const ConcurrentPoolArena&) = delete;
  ConcurrentPoolArena&
  operator=(const ConcurrentPoolArena&) = delete;

  ConcurrentPoolArena(ConcurrentPoolArena&& other) PF_NOEXCEPT
    : m_free_head(other.m_free_head.exchange(null, std::memory_order::seq_cst)),
      m_data(std::exchange(other.m_data, nullptr)),
      m_cap_mask(std::exchange(other.m_cap_mask, 0)),
      m_alignment(other.m_alignment),
      m_stride(other.m_stride),
      m_user_block_size(other.m_user_block_size) {}

  ConcurrentPoolArena&
  // NOLINTNEXTLINE(bugprone-exception-escape)
  operator=(ConcurrentPoolArena&& other) PF_NOEXCEPT {
    if (this != &other) {
      PF_REQUIRE(is_null());
      m_data = std::exchange(other.m_data, nullptr);
      m_cap_mask = std::exchange(other.m_cap_mask, 0);
      m_stride = other.m_stride;
      m_alignment = other.m_alignment;
      m_user_block_size = other.m_user_block_size;
      m_free_head = other.m_free_head.exchange(null, std::memory_order::seq_cst);
    }
    return *this;
  }

  ~ConcurrentPoolArena() PF_NOEXCEPT = default;

  [[nodiscard]] constexpr size_type
  block_capacity() const PF_NOEXCEPT {
    PF_REQUIRE(!is_null(), "a null arena has no capacity");
    return m_cap_mask + 1;
  }

  [[nodiscard]] constexpr size_type
  capacity() const PF_NOEXCEPT {
    PF_REQUIRE(!is_null(), "a null arena has no capacity");
    return block_capacity() * stride();
  }

  [[nodiscard]] constexpr Buffer
  storage() const PF_NOEXCEPT {
    return Buffer{.data = m_data, .size = capacity()};
  }

  [[nodiscard]] constexpr bool
  is_known_to(const Buffer& buffer) const PF_NOEXCEPT {
    if (buffer.is_null() || is_null()) return false;
    const std::uintptr_t first = pointer_cast<std::uintptr_t>(m_data);
    const std::uintptr_t last = first + capacity();
    const std::uintptr_t at = pointer_cast<std::uintptr_t>(buffer.data);
    return at >= first && at < last;
  }

  [[nodiscard]] constexpr bool
  full(const std::memory_order& order = std::memory_order::acquire) const PF_NOEXCEPT {
    return m_free_head.load(order) == null;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_data == nullptr;
  }

  [[nodiscard]] constexpr size_type
  alignment() const PF_NOEXCEPT {
    return m_alignment;
  }

  [[nodiscard]] constexpr size_type
  stride() const PF_NOEXCEPT {
    return m_stride;
  }

  [[nodiscard]] constexpr size_type
  block_size() const PF_NOEXCEPT {
    return m_user_block_size;
  }

  [[nodiscard]] constexpr const std::byte*
  resolve(size_type block_idx) const PF_NOEXCEPT {
    PF_REQUIRE(block_idx < block_capacity());
    return &m_data[block_idx * stride()];
  }

  [[nodiscard]] constexpr std::byte*
  resolve(size_type block_idx) PF_NOEXCEPT {
    PF_REQUIRE(block_idx < block_capacity());
    return &m_data[block_idx * stride()];
  }

  [[nodiscard]] constexpr const std::byte*
  resolve(const Slot& slot) const PF_NOEXCEPT {
    return resolve(slot.block_idx);
  }

  [[nodiscard]] constexpr std::byte*
  resolve(const Slot& slot) PF_NOEXCEPT {
    return resolve(slot.block_idx);
  }

  /**
   * @brief Allocates a block, the returned buffer covers the user block size,
   *        a null buffer is returned once the pool is exhausted
   */
  [[nodiscard]] Buffer
  allocate() PF_NOEXCEPT {
    const size_type block_idx = pop_block_();
    if (block_idx == null) {
      return Buffer::null();
    }
    return Buffer{.data = resolve(block_idx), .size = m_user_block_size};
  }

  /**
   * @brief Allocates a block wrapped in a slot that also carries its index,
   *        so it can be returned to the pool with @ref deallocate_slot
   *        instead of the pointer to index round trip of @ref deallocate.
   *        A null slot is returned once the pool is exhausted.
   */
  [[nodiscard]] Slot
  allocate_slot() PF_NOEXCEPT {
    const size_type block_idx = pop_block_();
    if (block_idx == null) {
      return Slot{.buffer = Buffer::null(), .block_idx = null};
    }
    return Slot{.buffer = Buffer{.data = resolve(block_idx), .size = m_user_block_size},
                .block_idx = block_idx};
  }

  [[nodiscard]] Buffer
  allocate(size_type size, size_type alignment = alignof(std::max_align_t)) PF_NOEXCEPT {
    PF_REQUIRE(size <= block_size());
    PF_REQUIRE(alignment <= m_alignment);
    return allocate();
  }

  /**
   * @brief Returns a block to the pool by pushing it onto the free list
   *
   * @note a claimed head is never pushed past: a popper holding the claim
   *       reads the head block's link, so pushing past it would unfreeze the
   *       link under its feet. The claim is always released in bounded steps,
   *       the spin below is bounded with it
   */
  void
  deallocate(size_type block_idx) PF_NOEXCEPT {
    size_type* const ptr = pointer_cast<size_type*>(resolve(block_idx));
    bool pushed = false;
    while (!pushed) {
      detail::spin_until([&] {
        size_type head = m_free_head.load(std::memory_order_acquire);

        // the null tag carries the claimed bit, an exhausted pool stays
        // pushable
        if (head != null && (head & claimed_bit) != 0) {
          return false;
        }

        // the link write is a relaxed atomic: its ordering comes entirely from
        // the head CAS protocol below (the release of the successful exchange
        // publishes it to the popper that claims the head), the atomic access
        // only makes the sharing visible to the thread sanitizer
        std::atomic_ref<size_type>(*ptr).store(head == null ? null : index_of(head),
                                               std::memory_order_relaxed);
        const size_type generation = head == null ? 0 : generation_of(head);

        if (m_free_head.compare_exchange_weak(
                head,
                tag_idx(bump_generation(generation), block_idx),
                std::memory_order_acq_rel)) {
          pushed = true;
        }
        return pushed;
      });
    }
  }

  void
  deallocate(const Buffer& buffer) PF_NOEXCEPT {
    PF_REQUIRE(buffer.size <= block_size());
    deallocate(buffer.data);
  }

  /**
   * @brief Returns a slot to the pool by index, sparing the pointer to index
   *        round trip of @ref deallocate(const Buffer&)
   */
  void
  deallocate_slot(const Slot& slot) PF_NOEXCEPT {
    PF_REQUIRE(!slot.is_null(), "cannot deallocate a null slot");
    deallocate(slot.block_idx);
  }

  /**
   * @brief Returns a block to the pool by pointer
   *
   * @note deallocating a null pointer is a no-op: @ref allocate hands out
   *       Buffer::null() once the pool is exhausted, so the null buffer must
   *       be safe to return
   */
  void
  deallocate(std::byte* ptr) PF_NOEXCEPT {
    if (ptr == nullptr) {
      return;
    }
    PF_REQUIRE_ASSUME(
        (pointer_cast<std::uintptr_t>(ptr) - pointer_cast<std::uintptr_t>(m_data)) %
            m_stride ==
        0);
    const size_type block_idx =
        (pointer_cast<std::uintptr_t>(ptr) - pointer_cast<std::uintptr_t>(m_data)) /
        m_stride;

    deallocate(block_idx);
  }

private:
  static constexpr size_type null = std::numeric_limits<size_type>::max();

  /**
   * @brief the top bit of the head tag, set while a popper owns the head and
   *        reads its link, see @ref pop_block_
   */
  static constexpr size_type claimed_bit =
      size_type{1} << static_cast<size_type>(std::numeric_limits<size_type>::digits - 1);

  PF_CACHE_LINE_ALIGN_VAR
  std::atomic<size_type> m_free_head{null};

  std::byte* m_data{nullptr};
  size_type m_cap_mask{0}; // in units of the stride
  size_type m_alignment{0};
  size_type m_stride{0};
  size_type m_user_block_size{0};

  /**
   * @brief Pops a block off the free list, returning its index or @ref null
   *        when the pool is exhausted
   *
   * @note the head is claimed before its link is read: without the claim a
   *       popper reading through a stale snapshot races with the block being
   *       popped, handed out and pushed back in the meantime, since the link
   *       lives in the block bytes the next owner writes. Holding the claim
   *       freezes the head: pushes spin on it, so the link read cannot
   *       race, and the claim is always released in bounded steps by
   *       completing the pop
   */
  [[nodiscard]] size_type
  pop_block_() PF_NOEXCEPT {
    for (;;) {
      size_type head = m_free_head.load(std::memory_order_acquire);

      if (head == null) {
        return null;
      }

      if ((head & claimed_bit) != 0) {
        // another popper holds the claim, it releases it in bounded steps
        detail::spin_until([&] {
          const size_type cur = m_free_head.load(std::memory_order_acquire);
          return cur == null || (cur & claimed_bit) == 0;
        });
        continue;
      }

      const size_type head_block_idx = index_of(head);
      const size_type claim = head | claimed_bit;

      if (!m_free_head.compare_exchange_weak(head, claim, std::memory_order_acq_rel)) {
        continue;
      }

      // a successful exchange leaves the expected holding the unclaimed
      // value, adopt the claim the head now carries
      head = claim;
      const size_type generation = generation_of(claim);
      bool released = false;

      for (;;) {
        detail::spin_until([&] {
          const size_type next_block_idx = get_next_block_idx_(head_block_idx);
          const size_type next_head =
              next_block_idx == null ? null : tag_idx(generation, next_block_idx);

          if (m_free_head.compare_exchange_weak(
                  head, next_head, std::memory_order_acq_rel)) {
            released = true;
            return true;
          }
          return head != claim;
        });
        if (released) {
          return head_block_idx;
        }
        if (head != claim) {
          // unreachable while pushes respect the claim, kept so a future
          // protocol change degrades to a retry instead of a deadlock
          break;
        }
      }
    }
  }

  constexpr void
  initialise_free_list() PF_NOEXCEPT {
    for (size_type i = 0; i < block_capacity(); i++) {
      const size_type next_idx = i + 1 == block_capacity() ? null : i + 1;
      std::construct_at(pointer_cast<size_type*>(&m_data[i * stride()]), next_idx);
    }
  }

  size_type
  get_next_block_idx_(size_type block_idx) const PF_NOEXCEPT {
    // same as the link write in deallocate: the popper reads this only after
    // claiming the head, so a relaxed atomic load suffices and the access is
    // visible to the thread sanitizer
    return std::atomic_ref<size_type>(
               *pointer_cast<size_type*>(&m_data[block_idx * stride()]))
        .load(std::memory_order_relaxed);
  }

  [[nodiscard]] constexpr size_type
  index_of(size_type tagged) const PF_NOEXCEPT {
    return tagged & m_cap_mask;
  }

  [[nodiscard]] constexpr size_type
  generation_of(size_type tagged) const PF_NOEXCEPT {
    return (tagged & ~(m_cap_mask | claimed_bit));
  }

  [[nodiscard]] constexpr size_type
  tag_idx(size_type generation, size_type index) const PF_NOEXCEPT {
    return (generation) | (index & m_cap_mask);
  }

  [[nodiscard]] constexpr size_type
  bump_generation(size_type generation) const PF_NOEXCEPT {
    // the claimed bit is masked off so a generation wrapping around the top
    // can never masquerade as a claim
    return (generation + block_capacity()) & ~claimed_bit;
  }
};

export class PoolArena {
public:
  using size_type = std::size_t;
  constexpr PoolArena() PF_NOEXCEPT = default;

  struct CreateParams {
    Buffer buffer;
    size_type block_size{};
    size_type block_count{};
    size_type alignment{0};
  };

  explicit PoolArena(const CreateParams& params) PF_NOEXCEPT
    : m_data(params.buffer.data),
      m_block_capacity(params.block_count),
      m_alignment(std::max(params.alignment, alignof(void*))),
      m_stride(std::max(align(params.block_size, alignment()), sizeof(size_type))),
      m_user_block_size(params.block_size) {
    PF_REQUIRE(std::has_single_bit(params.block_size));
    PF_REQUIRE(std::has_single_bit(params.block_count));
    PF_REQUIRE(pointer_cast<std::uintptr_t>(params.buffer.data) % alignment() == 0);
    PF_REQUIRE(params.buffer.size == params.block_count * m_stride);
    initialise_free_list();
  }

  PoolArena(const PoolArena&) = delete;
  PoolArena&
  operator=(const PoolArena&) = delete;

  PoolArena(PoolArena&& other) PF_NOEXCEPT
    : m_free_head(std::exchange(other.m_free_head, nullptr)),
      m_data(std::exchange(other.m_data, nullptr)),
      m_block_capacity(std::exchange(other.m_block_capacity, 0)),
      m_alignment(other.m_alignment),
      m_stride(other.m_stride),
      m_user_block_size(other.m_user_block_size) {}

  PoolArena&
  // NOLINTNEXTLINE(bugprone-exception-escape)
  operator=(PoolArena&& other) PF_NOEXCEPT {
    if (this != &other) {
      PF_REQUIRE(is_null());
      m_data = std::exchange(other.m_data, nullptr);
      m_block_capacity = std::exchange(other.m_block_capacity, 0);
      m_stride = other.m_stride;
      m_alignment = other.m_alignment;
      m_user_block_size = other.m_user_block_size;
      m_free_head = std::exchange(other.m_free_head, nullptr);
    }
    return *this;
  }

  ~PoolArena() PF_NOEXCEPT = default;

  [[nodiscard]] constexpr bool
  full() const PF_NOEXCEPT {
    return m_free_head == nullptr;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_data == nullptr;
  }

  [[nodiscard]] constexpr size_type
  alignment() const PF_NOEXCEPT {
    return m_alignment;
  }

  [[nodiscard]] constexpr size_type
  stride() const PF_NOEXCEPT {
    return m_stride;
  }

  [[nodiscard]] constexpr size_type
  block_size() const PF_NOEXCEPT {
    return m_user_block_size;
  }

  [[nodiscard]] constexpr size_type
  block_capacity() const PF_NOEXCEPT {
    return m_block_capacity;
  }

  [[nodiscard]] constexpr size_type
  capacity() const PF_NOEXCEPT {
    return block_capacity() * stride();
  }

  [[nodiscard]] constexpr bool
  is_known_to(const Buffer& buffer) const PF_NOEXCEPT {
    if (buffer.is_null() || is_null()) return false;
    const std::uintptr_t first = pointer_cast<std::uintptr_t>(m_data);
    const std::uintptr_t last = first + capacity();
    const std::uintptr_t at = pointer_cast<std::uintptr_t>(buffer.data);
    return at >= first && at < last;
  }

  /**
   * @brief Allocates a slot in the pool, returning the pointer to the allocated
   * memory, the buffer size is the requested block size
   *
   *
   */
  [[nodiscard]] Buffer
  allocate() PF_NOEXCEPT {
    if (m_free_head == nullptr) {
      return Buffer{.data = nullptr, .size = 0};
    }
    Link* old_head = std::exchange(m_free_head, m_free_head->next);
    std::destroy_at(old_head);
    return Buffer{.data = pointer_cast<std::byte*>(old_head), .size = m_user_block_size};
  }

  [[nodiscard]] Buffer
  allocate(std::size_t bytes,
           std::size_t alignment = alignof(std::max_align_t)) PF_NOEXCEPT {
    PF_REQUIRE(bytes <= block_size());
    PF_REQUIRE(alignment <= m_alignment);
    return allocate();
  }

  void
  deallocate(const Buffer& buffer) PF_NOEXCEPT {
    PF_REQUIRE(buffer.size <= block_size());
    deallocate(buffer.data);
  }

  /**
   * @brief Returns a block to the pool by pointer
   *
   * @note deallocating a null pointer is a no-op: @ref allocate hands out
   *       Buffer::null() once the pool is exhausted, so the null buffer must
   *       be safe to return
   */
  void
  deallocate(std::byte* ptr) PF_NOEXCEPT {
    if (ptr == nullptr) {
      return;
    }
    PF_REQUIRE_ASSUME(
        (pointer_cast<std::uintptr_t>(ptr) - pointer_cast<std::uintptr_t>(m_data)) %
            stride() ==
        0);

    PF_REQUIRE_ASSUME(pointer_cast<std::uintptr_t>(ptr) -
                          pointer_cast<std::uintptr_t>(m_data) <
                      capacity());
    m_free_head = std::construct_at(pointer_cast<Link*>(ptr), Link{.next = m_free_head});
  }

  constexpr const std::byte*
  data() const PF_NOEXCEPT {
    return m_data;
  }

private:
  struct Link {
    Link* next{nullptr};
  };

  Link* m_free_head{nullptr};
  std::byte* m_data{nullptr};
  size_type m_block_capacity{0};
  size_type m_alignment{0};
  size_type m_stride{0};
  size_type m_user_block_size{0};

  constexpr void
  initialise_free_list() PF_NOEXCEPT {
    Link* head{nullptr};
    for (std::size_t i = block_capacity(); i > 0; i--) {
      head = std::construct_at(pointer_cast<Link*>(&m_data[(i - 1) * stride()]),
                               Link{.next = head});
    }
    m_free_head = head;
  }
};

}
