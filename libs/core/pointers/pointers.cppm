module;

#include <bit>
#include <cstdint>
#include <type_traits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:pointers;

import :require;

export namespace pf {

template <typename PtrT>
concept PointerLike_c =
    std::is_pointer_v<PtrT> || std::is_same_v<std::uintptr_t, PtrT> ||
    std::is_same_v<std::intptr_t, PtrT> || std::is_same_v<std::ptrdiff_t, PtrT> ||
    std::is_same_v<PtrT, std::nullptr_t>;

template <typename T>
concept NullptrComparable_c = requires(T val) {
  { val != nullptr } -> std::same_as<bool>;
  { val == nullptr } -> std::same_as<bool>;
};

/**
 * @brief A non-null pointer wrapper
 *
 * NonNull<T> wraps a pointer type and guarantees the pointer is never null
 * at the API boundary. The constructor enforces this via the require system.
 *
 * - Implicit conversion to the underlying pointer type (T)
 * - Implicit conversion from NonNull<U> when U converts to T (e.g. T* to const T*)
 * - Explicit construction from pointer (cannot accidentally create one)
 * - Zero-overhead: same size/alignment as T
 *
 * @tparam T The pointer type
 */
template <typename T>
  requires PointerLike_c<T> && NullptrComparable_c<T>
class PF_GSL_POINTER NonNull {
public:
  using pointer_type = T;
  using element_type = std::remove_pointer_t<T>;

  /**
   * @brief Construct from a pointer - explicit to prevent accidental creation
   */
  constexpr explicit NonNull(T ptr) PF_NOEXCEPT : m_ptr(ptr) {
    PF_REQUIRE(ptr != nullptr, "NonNull constructed from null pointer");
  }

  template <typename U>
    requires std::is_pointer_v<U> && std::is_pointer_v<T> &&
             std::is_convertible_v<U, T> && (!std::is_same_v<U, T>)
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  constexpr NonNull(const NonNull<U>& other) PF_NOEXCEPT : m_ptr(other.get()) {
    [[assume(m_ptr != nullptr)]];
  }

  constexpr NonNull(const NonNull&) PF_NOEXCEPT = default;
  constexpr NonNull(NonNull&&) PF_NOEXCEPT = default;
  constexpr NonNull&
  operator=(const NonNull&) PF_NOEXCEPT = default;
  constexpr NonNull&
  operator=(NonNull&&) PF_NOEXCEPT = default;
  ~NonNull() = default;

  /**
   * @brief Implicit conversion to underlying pointer type
   */
  [[nodiscard]] constexpr
  // the implicit conversion to the raw pointer is the point of NonNull
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  operator T() const PF_NOEXCEPT {
    [[assume(m_ptr != nullptr)]];
    return m_ptr;
  }

  /**
   * @brief Dereference
   */
  [[nodiscard]] constexpr std::add_lvalue_reference_t<element_type>
  operator*() const PF_NOEXCEPT
    requires(!std::is_void_v<element_type>)
  {
    [[assume(m_ptr != nullptr)]];
    return *m_ptr;
  }

  /**
   * @brief Member access
   */
  [[nodiscard]] constexpr element_type*
  operator->() const PF_NOEXCEPT
    requires(!std::is_void_v<element_type>)
  {
    [[assume(m_ptr != nullptr)]];
    return m_ptr;
  }

  /**
   * @brief Explicit cast from pointer to NonNull
   */
  [[nodiscard]] static constexpr NonNull
  from(T ptr) PF_NOEXCEPT {
    return NonNull(ptr);
  }

  [[nodiscard]] constexpr T
  get() const PF_NOEXCEPT {
    [[assume(m_ptr != nullptr)]];
    return m_ptr;
  }

private:
  T m_ptr;
};

template <typename T>
concept NonNull_c = requires { typename T::pointer_type; } &&
                    std::same_as<T, NonNull<typename T::pointer_type>>;

template <typename ToT, PointerLike_c FromT>
  requires PointerLike_c<ToT> || NonNull_c<ToT>
[[nodiscard]] constexpr ToT
pointer_cast(FromT ptr) PF_NOEXCEPT {
  if constexpr (NonNull_c<ToT>) {
    return ToT::from(pointer_cast<typename ToT::pointer_type>(ptr));
  } else if (std::is_constant_evaluated()) {
    return std::bit_cast<ToT>(ptr); // NOLINT(bugprone-bitwise-pointer-cast)
  } else {
    return reinterpret_cast<ToT>(ptr);
  }
}

template <typename ToT, PointerLike_c FromT>
  requires NullptrComparable_c<FromT> && (PointerLike_c<ToT> || NonNull_c<ToT>)
[[nodiscard]] constexpr ToT
pointer_cast(NonNull<FromT> ptr) PF_NOEXCEPT {
  return pointer_cast<ToT>(static_cast<FromT>(ptr));
}

template <typename T>
[[nodiscard]] constexpr bool
is_aligned(void* ptr) PF_NOEXCEPT {
  return (pointer_cast<std::uintptr_t>(ptr) % alignof(T)) == 0;
}

template <typename T>
[[nodiscard]] constexpr bool
is_aligned(std::byte* ptr) PF_NOEXCEPT {
  return is_aligned<T>(pointer_cast<void*>(ptr));
}

template <typename T>
[[nodiscard]] constexpr bool
is_aligned(char* ptr) PF_NOEXCEPT {
  return is_aligned<T>(pointer_cast<void*>(ptr));
}

template <typename T>
[[nodiscard]] constexpr bool
is_aligned(unsigned char* ptr) PF_NOEXCEPT {
  return is_aligned<T>(pointer_cast<void*>(ptr));
}

/**
 * @brief Deduction guide for raw pointers
 */
template <typename T>
NonNull(T*) -> NonNull<T*>;

} // namespace pf
