module;

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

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

template <typename T>
struct IsStorageBufferBindings : std::false_type {};

template <std::size_t N>
struct IsStorageBufferBindings<std::array<StorageBufferBinding, N>> : std::true_type {};

} // namespace detail

template <typename T>
concept ShaderBindings_c = detail::IsStorageBufferBindings<std::remove_cv_t<T>>::value;

inline constexpr std::array<StorageBufferBinding, 1> default_storage_bindings{
    StorageBufferBinding{}};

}
