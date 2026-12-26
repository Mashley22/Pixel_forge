module;

#include <atomic>
#include <cstdint>
#include <ranges>
#include <thread>
#include <type_traits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.containers:utils.traits;

export namespace pf::detail {

/**
 *@brief re-checks a predicate a bounded number of times before a thread
 *  parks, a short spin is cheaper than a park and covers the case where a
 *  signal is already in flight
 */
template <class Predicate>
void
spin_until(Predicate&& predicate) PF_NOEXCEPT {
  using spin_count = std::uint32_t;

  constexpr spin_count spin_limit = 65536;
  constexpr spin_count yield_interval = 128;

  for (spin_count i = 0; i < spin_limit; ++i) {
    if (predicate()) {
      return;
    }
    if ((i & yield_interval) == yield_interval) {
      std::this_thread::yield();
    }
  }
}

}

export namespace pf::adapters {

template <typename Adapter>
concept Adapter_c = requires {
  typename Adapter::value_type;
  typename Adapter::size_type;
  typename Adapter::reference;
  typename Adapter::const_reference;
  typename Adapter::difference_type;
  typename Adapter::pointer;
  typename Adapter::const_pointer;
};

template <typename Adapter, typename Range>
concept CompatibleInputRange_c =
    Adapter_c<Adapter> && std::ranges::input_range<Range> &&
    std::ranges::sized_range<Range> &&
    (std::constructible_from<typename Adapter::value_type,
                             std::ranges::range_value_t<Range>> ||
     std::constructible_from<typename Adapter::value_type,
                             std::ranges::range_reference_t<Range>>);

template <typename Adapter, typename Range>
concept CompatibleOutputRange_c =
    Adapter_c<Adapter> && std::ranges::output_range<Range, typename Adapter::value_type>;

/**
 *@brief input range whose elements can be constructed without throwing
 *
 * Ticket-based queues reserve a block of cursors for a batch, so an exception
 * partway through a batch cannot leave reserved tickets uncommitted.
 */
template <typename It>
concept NothrowInputIterator_c = requires(It& it) {
  { *it } noexcept;
  { ++it } noexcept;
};

template <typename It, typename T>
concept NothrowOutputIterator_c = requires(It& it) {
  { *it } noexcept;
  { ++it } noexcept;
  { *it = std::declval<T&&>() } noexcept;
};

template <typename Adapter, typename Range>
concept CompatibleNothrowInputRange_c =
    CompatibleInputRange_c<Adapter, Range> &&
    requires(Range& range) {
      { std::ranges::begin(range) } noexcept;
    } && NothrowInputIterator_c<decltype(std::ranges::begin(std::declval<Range&>()))> &&
    (std::is_lvalue_reference_v<Range> &&
             std::is_constructible_v<typename Adapter::value_type,
                                     std::ranges::range_reference_t<Range>>
         ? std::is_nothrow_constructible_v<typename Adapter::value_type,
                                           std::ranges::range_reference_t<Range>>
         : std::is_nothrow_constructible_v<typename Adapter::value_type,
                                           decltype(std::move(*std::ranges::begin(
                                               std::declval<Range&>())))>);

template <typename Adapter, typename Range>
concept CompatibleNothrowOutputRange_c =
    CompatibleOutputRange_c<Adapter, Range> && std::ranges::sized_range<Range> &&
    requires(Range& range) {
      { std::ranges::begin(range) } noexcept;
    } &&
    NothrowOutputIterator_c<decltype(std::ranges::begin(std::declval<Range&>())),
                            typename Adapter::value_type> &&
    std::is_nothrow_destructible_v<typename Adapter::value_type>;

template <typename T>
concept ForwardIterable_c = requires(T val) {
  { val.next() } -> std::convertible_to<T*>;
};

template <typename T>
concept AtomicForwardIterable_c = requires(T val) {
  { val.next() } -> std::same_as<std::atomic<T*>&>;
};

}
