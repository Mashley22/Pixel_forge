module;

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <type_traits>
#include <utility>

export module PixelForge.gpu:bindings;

import PixelForge.core;
import :storage_buffer;

export namespace pf::gpu {

enum class AccessFlagBits : std::uint16_t {
  None = 0,
  Read = 1u << 0,
  Write = 1u << 1,
};

// NOLINTNEXTLINE
using AccessFlags = Flag<AccessFlagBits>;

template <typename T>
concept ShaderBindingDesc_c = requires(T val) {
  typename T::input_type;
  { val.set } -> std::convertible_to<std::uint32_t>;
  { val.binding } -> std::convertible_to<std::uint32_t>;
  { val.flags } -> std::convertible_to<AccessFlags>;
};

struct StorageBufferBinding {
  using input_type = StorageBuffer;
  std::uint32_t set{0};
  std::uint32_t binding{0};
  AccessFlags flags{AccessFlagBits::None};

  [[nodiscard]] constexpr bool
  operator==(const StorageBufferBinding&) const = default;
};

static_assert(ShaderBindingDesc_c<StorageBufferBinding>);

namespace detail {

template <std::size_t I, typename T>
struct BindingSlot {
  T desc;
};

template <typename Seq, typename Tuple>
struct BindingSlots;

template <std::size_t... Is, typename... Ts>
struct BindingSlots<std::index_sequence<Is...>, std::tuple<Ts...>>
  : BindingSlot<Is, Ts>... {};

} // namespace detail

// Structural pack of binding descriptors for mixed-type `Bindings` template
// arguments where a heterogeneous std::array is not possible.
template <ShaderBindingDesc_c... Descs>
struct BindingList
  : detail::BindingSlots<std::index_sequence_for<Descs...>, std::tuple<Descs...>> {
  static_assert(sizeof...(Descs) > 0, "binding list must not be empty");

  using slots =
      detail::BindingSlots<std::index_sequence_for<Descs...>, std::tuple<Descs...>>;
  using input_types = std::tuple<typename Descs::input_type...>;

  explicit constexpr BindingList(Descs... descs) : slots{{std::move(descs)}...} {}

  [[nodiscard]] static constexpr std::size_t
  size() noexcept {
    return sizeof...(Descs);
  }

  template <std::size_t I>
  [[nodiscard]] constexpr const auto&
  get() const noexcept {
    static_assert(I < sizeof...(Descs));
    using slot_type =
        detail::BindingSlot<I, std::tuple_element_t<I, std::tuple<Descs...>>>;
    return static_cast<const slot_type&>(*this).desc;
  }

  template <typename F>
  constexpr void
  visit(std::size_t index, F&& f) const {
    dispatch_at<0>(index, std::forward<F>(f));
  }

  [[nodiscard]] constexpr bool
  operator==(const BindingList& other) const noexcept {
    return [&]<std::size_t... Is>(std::index_sequence<Is...>) {
      return ((get<Is>() == other.template get<Is>()) && ...);
    }(std::make_index_sequence<sizeof...(Descs)>{});
  }

private:
  template <std::size_t I, typename F>
  constexpr void
  dispatch_at(std::size_t index, F&& f) const {
    if constexpr (I < sizeof...(Descs)) {
      if (index == I) {
        f(get<I>());
        return;
      }
      dispatch_at<I + 1>(index, std::forward<F>(f));
    }
  }
};

namespace detail {

template <typename T>
struct IsBindingList : std::false_type {};

template <ShaderBindingDesc_c... Descs>
struct IsBindingList<BindingList<Descs...>> : std::true_type {};

} // namespace detail

template <typename T>
concept ShaderBindings_c = detail::IsBindingList<std::remove_cv_t<T>>::value;

template <std::size_t I, ShaderBindings_c T>
[[nodiscard]] constexpr const auto&
binding_at(const T& bindings) noexcept {
  return bindings.template get<I>();
}

inline constexpr BindingList<StorageBufferBinding> default_storage_bindings{
    StorageBufferBinding{}};

}
