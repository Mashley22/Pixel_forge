module;

#include <atomic>
#include <ranges>

export module PixelForge.containers:utils.traits;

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

template <typename T>
concept ForwardIterable_c = requires(T val) {
  { val.next() } -> std::convertible_to<T*>;
};

template <typename T>
concept AtomicForwardIterable_c = requires(T val) {
  { val.next() } -> std::same_as<std::atomic<T*>&>;
};

}
