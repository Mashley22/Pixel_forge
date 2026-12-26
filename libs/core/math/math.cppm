module;

#include <concepts>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:math;

namespace pf {

export namespace math {

/**
 *@brief Checks whether a value is an exact power of two
 *
 *@tparam T unsigned integral type
 *@param val value to inspect
 *
 *@return true if @p val is a non-zero power of two, false otherwise
 * (including zero)
 */
template <std::unsigned_integral T>
[[nodiscard]]
constexpr bool
is_power_of_two(T val) PF_NOEXCEPT {
  return (val != 0) && ((val & (val - 1)) == 0);
}

}

}
