module;

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <thread>
#include <type_traits>
#include <utility>

#include <PixelForge/containers/macros.hpp>
#include <PixelForge/core/macros.hpp>

export module PixelForge.containers:spmcRingQueue;

import :utils.traits;

import PixelForge.core;

namespace pf::detail {

/**
 *@brief re-checks a predicate a bounded number of times before a thread
 *  parks, a short spin is cheaper than a park and covers the case where a
 *  signal is already in flight
 */
template <class Predicate>
void
spmc_spin_until(Predicate&& predicate) PF_NOEXCEPT {
  using spin_count = std::uint32_t;

  constexpr spin_count spin_limit = 65536;

  for (spin_count i = 0; i < spin_limit; ++i) {
    if (predicate()) {
      return;
    }
    constexpr spin_count yield_interval = 128;
    if ((i & yield_interval) == yield_interval) {
      std::this_thread::yield();
    }
  }
}

}

export namespace pf::adapters {

/**
 *@brief a bounded queue, represented via a ring, intended for multi
 *  threaded use with a single producer and multiple consumers
 *
 *@note consumers take tickets before touching a slot and the committed
 *  cursor only advances in ticket order, so a consumer cannot read a slot
 *  ahead of an earlier ticket or hand the same slot back twice
 *
 *@note publishing a slot is a release on the write cursor, a consumer
 *  acquires it before it reads the slot, and handing a slot back is a release
 *  on the read committed cursor that the producer acquires before reusing it
 *
 *@note the producer must be the only thread calling push, and the try_
 *  operations on the consumer side admit a single pop at a time and report
 *  failure when another consumer is midway through one
 *
 *@note the queue must be drained before it is destroyed
 */
template <typename T>
class PF_GSL_OWNER(T) SPMCRingQueue {
public:
  struct Traits {
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = value_type&;
    using const_reference = const value_type&;
    using pointer = T*;
    using const_pointer = const T*;
    using storage_type = T;

    static constexpr bool is_nothrow_copy_construct_v =
        std::is_nothrow_copy_constructible_v<T>;
    static constexpr bool is_nothrow_move_construct_v =
        std::is_nothrow_move_constructible_v<T>;
    template <typename... VArgs>
    static constexpr bool is_nothrow_construct_v =
        std::is_nothrow_constructible_v<T, VArgs...>;
  };

  PF_CONTAINERS_INHERIT_TRAITS(Traits);

  /**
   *@brief Constructs a queue over a typed ObjectStorage
   *
   * The storage's data pointer must be aligned for @p T and its size must be
   * a power of two. The storage holds raw storage, the queue constructs and
   * destroys the values in it, and it must outlive the queue.
   */
  explicit SPMCRingQueue(ObjectStorage<storage_type> storage) PF_NOEXCEPT
    : m_data(pointer_cast<pointer>(storage.data)),
      m_mask(storage.size - 1) {
    PF_REQUIRE(valid_init());
  }

  ~SPMCRingQueue() PF_NOEXCEPT {
    PF_REQUIRE(empty(), "SPMC ring queue should be drained before destruction");
  }

  SPMCRingQueue(const SPMCRingQueue&) = delete;
  SPMCRingQueue(SPMCRingQueue&&) = delete;
  SPMCRingQueue&
  operator=(const SPMCRingQueue&) = delete;
  SPMCRingQueue&
  operator=(SPMCRingQueue&&) = delete;

  [[nodiscard]] constexpr size_type
  capacity() const PF_NOEXCEPT {
    return m_mask + 1;
  }

  /**
   *@brief the number of values that have been written to the queue but do not
   * have a read reserved
   */
  [[nodiscard]] size_type
  size() const PF_NOEXCEPT {
    const size_type consumed = m_read.reserved.load(std::memory_order_acquire);
    const size_type produced = m_write.load(std::memory_order_acquire);
    return produced - consumed;
  }

  [[nodiscard]] size_type
  remaining() const PF_NOEXCEPT {
    return capacity() - size();
  }

  [[nodiscard]] bool
  empty() const PF_NOEXCEPT {
    return size() == 0;
  }

  /**
   *@brief true when no slot is definitely free
   *
   *@note a slot that has been reserved by a consumer but not yet read is
   *  counted as taken, so this can be true while \ref size is smaller than
   *  the capacity
   */
  [[nodiscard]] bool
  full() const PF_NOEXCEPT {
    const size_type consumed = m_read.committed.load(std::memory_order_acquire);
    const size_type produced = m_write.load(std::memory_order_acquire);
    return (produced - consumed) >= capacity();
  }

  /**
   *@brief constructs a value in the next slot
   *
   *@note only the single producer thread may call this
   *
   *@returns false when the queue is full
   */
  template <class... VArgs>
  bool
  try_emplace(VArgs&&... args)
      PF_NOEXCEPT_COND(Traits::template is_nothrow_construct_v<VArgs...>) {

    const size_type consumed = m_read.committed.load(std::memory_order_acquire);
    const size_type reserved = m_write.load(std::memory_order_relaxed);
    if ((reserved - consumed) >= capacity()) {
      return false;
    }

    std::construct_at(&m_data[idx(reserved)], std::forward<VArgs>(args)...);
    m_write.store(reserved + 1, std::memory_order_release);

    return true;
  }

  /**
   *@brief constructs a value in the next slot, waiting for a free slot
   *
   *@note only the single producer thread may call this
   */
  template <class... VArgs>
  bool
  wait_emplace(VArgs&&... args)
      PF_NOEXCEPT_COND(Traits::template is_nothrow_construct_v<VArgs...>) {
    for (;;) {
      const size_type consumed = m_read.committed.load(std::memory_order_acquire);
      const size_type reserved = m_write.load(std::memory_order_relaxed);
      if ((reserved - consumed) < capacity()) {
        std::construct_at(&m_data[idx(reserved)], std::forward<VArgs>(args)...);
        m_write.store(reserved + 1, std::memory_order_release);
        return true;
      }

      detail::spmc_spin_until(
          [&] { return m_read.committed.load(std::memory_order_acquire) != consumed; });
    }
  }

  /**
   *@brief removes the value at the front of the queue
   *
   *@returns std::nullopt when the queue is empty or another consumer is
   *  midway through a pop
   */
  [[nodiscard]] std::optional<value_type>
  try_pop() PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v) {
    const size_type produced = m_write.load(std::memory_order_acquire);
    const size_type committed = m_read.committed.load(std::memory_order_acquire);
    size_type reserved = m_read.reserved.load(std::memory_order_relaxed);

    // a slot that is reserved but not yet written cannot be read, and
    // committing out of ticket order would hand the same slot out twice
    if (produced <= reserved || reserved != committed) {
      return std::nullopt;
    }

    if (!m_read.reserved.compare_exchange_weak(reserved,
                                               reserved + 1,
                                               std::memory_order_acq_rel,
                                               std::memory_order_relaxed)) {
      return std::nullopt;
    }

    std::optional<value_type> popped{std::move(m_data[idx(reserved)])};
    std::destroy_at(&m_data[idx(reserved)]);
    m_read.committed.fetch_add(1, std::memory_order_release);

    return popped;
  }

  /**
   *@brief removes the value at the front of the queue, waiting for a value
   *  and for the turn of the consumers ahead
   */
  [[nodiscard]] std::optional<value_type>
  wait_pop() PF_NOEXCEPT_COND(Traits::is_nothrow_move_construct_v) {
    size_type reserved = 0;

    for (;;) {
      const size_type produced = m_write.load(std::memory_order_acquire);
      reserved = m_read.reserved.load(std::memory_order_relaxed);
      if (produced <= reserved) {
        detail::spmc_spin_until(
            [&] { return m_write.load(std::memory_order_acquire) != produced; });
        continue;
      }

      if (m_read.reserved.compare_exchange_weak(reserved,
                                                reserved + 1,
                                                std::memory_order_acq_rel,
                                                std::memory_order_relaxed)) {
        break;
      }
    }

    for (;;) {
      const size_type cur = m_read.committed.load(std::memory_order_acquire);
      if (cur == reserved) {
        break;
      }
      detail::spmc_spin_until(
          [&]() { return m_read.committed.load(std::memory_order_acquire) != cur; });
    }

    std::optional<value_type> popped{std::move(m_data[idx(reserved)])};
    std::destroy_at(&m_data[idx(reserved)]);
    m_read.committed.store(reserved + 1, std::memory_order_release);

    return popped;
  }

  template <class... VArgs>
  bool
  try_push(VArgs&&... args)
      PF_NOEXCEPT_COND(Traits::template is_nothrow_construct_v<VArgs...>) {
    return try_emplace(std::forward<VArgs>(args)...);
  }

  template <class... VArgs>
  bool
  wait_push(VArgs&&... args)
      PF_NOEXCEPT_COND(Traits::template is_nothrow_construct_v<VArgs...>) {
    return wait_emplace(std::forward<VArgs>(args)...);
  }

  template <typename RangeT>
    requires CompatibleInputRange_c<SPMCRingQueue<T>, RangeT>
  bool
  try_push_range(RangeT&& range) {
    const size_type count = static_cast<size_type>(std::ranges::size(range));
    if (count == 0) {
      return true;
    }

    const size_type consumed = m_read.committed.load(std::memory_order_acquire);
    const size_type reserved = m_write.load(std::memory_order_relaxed);
    if (reserved - consumed > capacity() || count > capacity() - (reserved - consumed)) {
      return false;
    }

    push_batch_(reserved, std::forward<RangeT>(range), count);
    return true;
  }

  template <typename RangeT>
    requires CompatibleInputRange_c<SPMCRingQueue<T>, RangeT>
  bool
  wait_push_range(RangeT&& range) {
    const size_type count = static_cast<size_type>(std::ranges::size(range));
    if (count == 0) {
      return true;
    }
    PF_REQUIRE(count <= capacity(), "push range exceeds queue capacity");

    for (;;) {
      const size_type consumed = m_read.committed.load(std::memory_order_acquire);
      const size_type reserved = m_write.load(std::memory_order_relaxed);
      if (reserved - consumed <= capacity() &&
          count <= capacity() - (reserved - consumed)) {
        push_batch_(reserved, std::forward<RangeT>(range), count);
        return true;
      }
      detail::spmc_spin_until(
          [&] { return m_read.committed.load(std::memory_order_acquire) != consumed; });
    }
  }

  template <typename RangeT>
    requires CompatibleNothrowOutputRange_c<SPMCRingQueue<T>, RangeT>
  bool
  try_pop_range(RangeT&& range) {
    const size_type count = static_cast<size_type>(std::ranges::size(range));
    if (count == 0) {
      return true;
    }

    const size_type produced = m_write.load(std::memory_order_acquire);
    const size_type committed = m_read.committed.load(std::memory_order_acquire);
    size_type reserved = m_read.reserved.load(std::memory_order_relaxed);
    if (committed != reserved || produced < reserved || count > produced - reserved) {
      return false;
    }

    if (!m_read.reserved.compare_exchange_strong(reserved,
                                                 reserved + count,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_relaxed)) {
      return false;
    }

    pop_batch_(reserved, std::forward<RangeT>(range), count);
    return true;
  }

  template <typename RangeT>
    requires CompatibleNothrowOutputRange_c<SPMCRingQueue<T>, RangeT>
  bool
  wait_pop_range(RangeT&& range) {
    const size_type count = static_cast<size_type>(std::ranges::size(range));
    if (count == 0) {
      return true;
    }
    PF_REQUIRE(count <= capacity(), "pop range exceeds queue capacity");

    size_type reserved = 0;
    for (;;) {
      const size_type produced = m_write.load(std::memory_order_acquire);
      reserved = m_read.reserved.load(std::memory_order_relaxed);
      if (produced >= reserved && count <= produced - reserved) {
        if (m_read.reserved.compare_exchange_weak(reserved,
                                                  reserved + count,
                                                  std::memory_order_acq_rel,
                                                  std::memory_order_relaxed)) {
          break;
        }
      } else {
        detail::spmc_spin_until(
            [&] { return m_write.load(std::memory_order_acquire) != produced; });
      }
    }

    for (;;) {
      const size_type cur = m_read.committed.load(std::memory_order_acquire);
      if (cur == reserved) {
        break;
      }
      detail::spmc_spin_until(
          [&] { return m_read.committed.load(std::memory_order_acquire) != cur; });
    }

    pop_batch_(reserved, std::forward<RangeT>(range), count);
    return true;
  }

private:
  template <typename RangeT>
  void
  push_batch_(size_type start, RangeT&& range, size_type count) {
    size_type written = 0;
    auto first = std::ranges::begin(range);
    try {
      for (; written < count; ++written, ++first) {
        if constexpr (std::is_lvalue_reference_v<RangeT> &&
                      std::is_constructible_v<value_type,
                                              std::ranges::range_reference_t<RangeT>>) {
          std::construct_at(&m_data[idx(start + written)], *first);
        } else if constexpr (std::is_constructible_v<
                                 value_type,
                                 std::ranges::range_rvalue_reference_t<RangeT>>) {
          std::construct_at(&m_data[idx(start + written)], std::move(*first));
        } else {
          std::construct_at(&m_data[idx(start + written)], value_type(*first));
        }
      }
    } catch (...) {
      m_write.store(start + written, std::memory_order_release);
      throw;
    }
    m_write.store(start + count, std::memory_order_release);
  }

  template <typename RangeT>
  void
  pop_batch_(size_type start, RangeT&& range, size_type count) {
    auto out = std::ranges::begin(range);
    for (size_type i = 0; i < count; ++i, ++out) {
      *out = std::move(m_data[idx(start + i)]);
      std::destroy_at(&m_data[idx(start + i)]);
    }
    m_read.committed.store(start + count, std::memory_order_release);
  }

  struct ReadCursors {
    PF_CACHE_LINE_ALIGN_VAR std::atomic<size_type> reserved{0};
    PF_CACHE_LINE_ALIGN_VAR std::atomic<size_type> committed{0};
  };

  [[nodiscard]] constexpr size_type
  idx(size_type num) const PF_NOEXCEPT {
    PF_REQUIRE_ASSUME(m_data != nullptr && m_mask > 0);
    return num & m_mask;
  }

  [[nodiscard]] constexpr bool
  valid_init() const PF_NOEXCEPT {
    return m_data != nullptr && capacity() > 0 && std::has_single_bit(capacity());
  }

  pointer m_data{nullptr};
  size_type m_mask{0};

  PF_CACHE_LINE_ALIGN_VAR std::atomic<size_type> m_write{0};
  PF_CACHE_LINE_ALIGN_VAR ReadCursors m_read;
};

}
