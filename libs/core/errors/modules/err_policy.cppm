module;

#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:errors.errPolicy;

import :require;

export namespace pf {

/**
 *@brief Concept for policies returning a non-void result on success
 *
 *@note Fail is defined per use since that can get quite specific depending
 *      on different failure coniditions
 *
 *@tparam Policy the policy type
 *@tparam ResultType value produced on the success path
 */
template <class Policy, typename ResultType>
concept ErrPolicy_c = !std::is_same_v<ResultType, void> &&
                      requires(const ResultType& lvalue, ResultType&& rvalue) {
                        /**
                         *@brief whether a given policy introduces new exceptions that can
                         * be thrown i.e. optionals do not introduce new exceptions that
                         * can throw from within the function
                         *
                         */
                        typename std::bool_constant<Policy::is_noexcept>;
                        typename std::bool_constant<Policy::enabled>;

                        typename Policy::return_type;

                        {
                          Policy::success(std::forward<ResultType>(rvalue))
                        } -> std::same_as<typename Policy::return_type>;
                        {
                          Policy::success(static_cast<ResultType&&>(rvalue))
                        } -> std::same_as<typename Policy::return_type>;

                        {
                          Policy::success(lvalue)
                        } -> std::same_as<typename Policy::return_type>;
                      };

/**
 *@brief Concept for policies whose success path carries no value
 *
 *@tparam VoidPolicy the policy type
 */
template <class VoidPolicy>
concept VoidErrPolicy_c = requires() {
  typename std::bool_constant<VoidPolicy::is_noexcept>;
  typename std::bool_constant<VoidPolicy::enabled>;

  typename VoidPolicy::return_type;

  { VoidPolicy::success() } -> std::same_as<typename VoidPolicy::return_type>;
};

/**
 *@brief Policy treating failure as unreachable: fail() traps via pf::require
 * in debug and is UB otherwise. Only use where the error path cannot occur.
 *
 *@note success returns the value unchanged, adding no overhead
 *
 *@tparam ResultType value produced on the success path
 */
template <typename ResultType, const std::string_view& FailMsg>
struct ErrPolicyNothing {
  static constexpr bool is_noexcept = true;
  static constexpr bool enabled =
#ifdef NDEBUG
      false;
#else
      true;
#endif

  using return_type = ResultType;

  [[nodiscard]] static constexpr return_type
  success(ResultType&& successful_result) PF_NOEXCEPT {
    return std::forward<ResultType>(successful_result);
  }

  [[nodiscard]] static constexpr return_type
  success(const ResultType& successful_result) PF_NOEXCEPT {
    return successful_result;
  }

  [[noreturn]] static constexpr return_type
  fail([[maybe_unused]] const char* str) PF_NOEXCEPT {
    PF_REQUIRE(false, str);
    std::unreachable();
  }

  template <class... VArgs>
  [[noreturn]] static constexpr return_type
  fail([[maybe_unused]] VArgs... args) PF_NOEXCEPT {
    PF_REQUIRE(false, FailMsg);
    std::unreachable();
  }
};

/**
 *@brief Void specialisation of ErrPolicyNothing for operations without a
 * meaningful result
 */
template <const std::string_view& FailMsg>
struct ErrPolicyNothing<void, FailMsg> {
  static constexpr bool is_noexcept = true;
  static constexpr bool enabled =
#ifdef NDEBUG
      false;
#else
      true;
#endif

  using return_type = void;

  static constexpr void
  success() PF_NOEXCEPT {};

  template <class... VArgs>
  static constexpr return_type
  fail(VArgs... args) PF_NOEXCEPT {
    PF_REQUIRE(false, FailMsg);
    ((void) args, ...);
    return;
  }
};

/**
 *@brief Policy reporting failure as an empty std::optional instead of
 * throwing; introduces no new exceptions itself
 *
 *@tparam ResultType element type of the returned optional
 */
template <typename ResultType>
struct ErrPolicyOptional {
  static_assert(!std::is_same_v<ResultType, void>, "A little silly");

  static constexpr bool is_noexcept = true;
  static constexpr bool enabled = true;
  using return_type = std::optional<ResultType>;

  [[nodiscard]] static constexpr return_type
  success(ResultType&& successful_result)
      PF_NOEXCEPT_COND(std::is_nothrow_constructible_v<ResultType, ResultType&&>) {
    return std::make_optional(std::forward<ResultType>(successful_result));
  }

  [[nodiscard]] static constexpr return_type
  success(const ResultType& successful_result)
      PF_NOEXCEPT_COND(std::is_nothrow_constructible_v<ResultType, const ResultType&>) {
    return std::make_optional(successful_result);
  }

  template <class... VArgs>
  [[nodiscard]] static constexpr return_type
  fail(VArgs... args) PF_NOEXCEPT {
    ((void) args, ...);
    return std::nullopt;
  }
};

/**
 *@brief Void specialisation of ErrPolicyOptional, maps success/failure onto
 * plain bool
 */
template <>
struct ErrPolicyOptional<void> {

  static constexpr bool is_noexcept = true;
  static constexpr bool enabled = true;
  using return_type = bool;

  [[nodiscard]] static constexpr return_type
  success() PF_NOEXCEPT {
    return true;
  };

  template <class... VArgs>
  [[nodiscard]] static constexpr return_type
  fail(VArgs... args) PF_NOEXCEPT {
    ((void) args, ...);
    return false;
  }
};

/**
 *@brief Policy throwing @p ExceptionT on failure
 *
 *@tparam ResultType value produced on the success path
 *@tparam ExceptionT exception type thrown by fail(), forwarded any extra
 * arguments fail() received
 */
template <typename ResultType, class ExceptionT>
struct ErrPolicyThrows {
  static constexpr bool is_noexcept = false;
  static constexpr bool enabled = true;
  using return_type = ResultType;

  [[nodiscard]] static constexpr return_type
  success(ResultType&& successful_result)
      PF_NOEXCEPT_COND(std::is_nothrow_constructible_v<ResultType, ResultType&&>) {
    return std::forward<ResultType>(successful_result);
  }

  [[nodiscard]] static constexpr return_type
  success(const ResultType& successful_result)
      PF_NOEXCEPT_COND(std::is_nothrow_constructible_v<ResultType, const ResultType&>) {
    return successful_result;
  }

  template <class... VArgs>
  [[noreturn]] static constexpr return_type
  fail(VArgs... args) {
    throw ExceptionT{std::forward<VArgs>(args)...};
  }
};

/**
 *@brief Void specialisation of ErrPolicyThrows for operations without a
 * meaningful result
 *
 *@tparam ExceptionT exception type thrown by fail()
 */
template <class ExceptionT>
struct ErrPolicyThrows<void, ExceptionT> {
  static constexpr bool is_noexcept = false;
  static constexpr bool enabled = true;
  using return_type = void;

  static constexpr return_type
  success() PF_NOEXCEPT {}

  template <class... VArgs>
  static constexpr return_type
  fail(VArgs... args) {
    throw ExceptionT{std::forward<VArgs>(args)...};
  }
};

}

namespace pf {

namespace {

constexpr std::string_view dummy_str_view = "";
static_assert(ErrPolicy_c<ErrPolicyNothing<int, dummy_str_view>, int>);
static_assert(!ErrPolicy_c<ErrPolicyNothing<void, dummy_str_view>, void>);
static_assert(VoidErrPolicy_c<ErrPolicyNothing<void, dummy_str_view>>);

static_assert(ErrPolicy_c<ErrPolicyOptional<int>, int>);
static_assert(!ErrPolicy_c<ErrPolicyOptional<void>, void>);
static_assert(VoidErrPolicy_c<ErrPolicyOptional<void>>);

static_assert(ErrPolicy_c<ErrPolicyThrows<int, int>, int>);
static_assert(!ErrPolicy_c<ErrPolicyThrows<void, int>, void>);
static_assert(VoidErrPolicy_c<ErrPolicyThrows<void, int>>);

#ifndef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
struct ThrowingMoveNoexceptCopy {
  ThrowingMoveNoexceptCopy() = default;
  ~ThrowingMoveNoexceptCopy() = default;
  ThrowingMoveNoexceptCopy(const ThrowingMoveNoexceptCopy&) noexcept {}
  ThrowingMoveNoexceptCopy&
  operator=(const ThrowingMoveNoexceptCopy&) = default;
  // NOLINTNEXTLINE(performance-noexcept-move-constructor) deliberate throwing probe
  ThrowingMoveNoexceptCopy(ThrowingMoveNoexceptCopy&&) {}
  ThrowingMoveNoexceptCopy&
  operator=(ThrowingMoveNoexceptCopy&&) = default;
};

struct NothrowMoveThrowingCopy {
  NothrowMoveThrowingCopy() = default;
  ~NothrowMoveThrowingCopy() = default;
  NothrowMoveThrowingCopy(const NothrowMoveThrowingCopy&) {}
  NothrowMoveThrowingCopy&
  operator=(const NothrowMoveThrowingCopy&) = default;
  NothrowMoveThrowingCopy(NothrowMoveThrowingCopy&&) noexcept {}
  NothrowMoveThrowingCopy&
  operator=(NothrowMoveThrowingCopy&&) = default;
};

static_assert(noexcept(ErrPolicyOptional<int>::success(0)));
static_assert(noexcept(ErrPolicyOptional<int>::success(std::declval<const int&>())));
static_assert(!noexcept(ErrPolicyOptional<ThrowingMoveNoexceptCopy>::success(
    std::declval<ThrowingMoveNoexceptCopy>())));
static_assert(noexcept(ErrPolicyOptional<ThrowingMoveNoexceptCopy>::success(
    std::declval<const ThrowingMoveNoexceptCopy&>())));
static_assert(noexcept(ErrPolicyOptional<NothrowMoveThrowingCopy>::success(
    std::declval<NothrowMoveThrowingCopy>())));
static_assert(!noexcept(ErrPolicyOptional<NothrowMoveThrowingCopy>::success(
    std::declval<const NothrowMoveThrowingCopy&>())));

static_assert(noexcept(ErrPolicyThrows<int, int>::success(0)));
static_assert(noexcept(ErrPolicyThrows<int, int>::success(std::declval<const int&>())));
static_assert(!noexcept(ErrPolicyThrows<ThrowingMoveNoexceptCopy, int>::success(
    std::declval<ThrowingMoveNoexceptCopy>())));
static_assert(noexcept(ErrPolicyThrows<ThrowingMoveNoexceptCopy, int>::success(
    std::declval<const ThrowingMoveNoexceptCopy&>())));
static_assert(noexcept(ErrPolicyThrows<NothrowMoveThrowingCopy, int>::success(
    std::declval<NothrowMoveThrowingCopy>())));
static_assert(!noexcept(ErrPolicyThrows<NothrowMoveThrowingCopy, int>::success(
    std::declval<const NothrowMoveThrowingCopy&>())));

static_assert(noexcept(ErrPolicyOptional<void>::success()));
static_assert(noexcept(ErrPolicyThrows<void, int>::success()));
#endif

}

}
