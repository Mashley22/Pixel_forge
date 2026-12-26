#ifndef PIXELFORGE_CORE_MACROS_HPP
#define PIXELFORGE_CORE_MACROS_HPP

#include <new>

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
#define PF_NOEXCEPT
#define PF_NOEXCEPT_COND(...)
#else
#define PF_NOEXCEPT_COND(...) noexcept(__VA_ARGS__)
#define PF_NOEXCEPT noexcept
#endif

#define PF_CACHE_LINE_SIZE std::hardware_destructive_interference_size
#define PF_CACHE_LINE_ALIGN_VAR alignas(PF_CACHE_LINE_SIZE)

#ifdef _MSC_VER
#define PF_PURE_FUNC
#define PF_CONST_FUNC __declspec(restrict)
#elif defined(__GNUC__) || defined(__clang__)
#define PF_PURE_FUNC __attribute__((pure))
#define PF_CONST_FUNC __attribute__((const))
#endif

#ifdef _MSC_VER
#define PF_CACHE_LINE_ALIGN_FUNC __declspec(align(PF_CACHE_LINE_SIZE))
#define PF_NOINLINE_FUNC __declspec(noinline)
#define PF_NOINLINE_CACHE_LINE_ALIGN_FUNC \
  __declspec(align(PF_CACHE_LINE_SIZE)) __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define PF_CACHE_LINE_ALIGN_FUNC __attribute__((aligned(PF_CACHE_LINE_SIZE)))
#define PF_NOINLINE_FUNC __attribute__((noinline))
#define PF_NOINLINE_CACHE_LINE_ALIGN_FUNC \
  __attribute__((noinline, aligned(PF_CACHE_LINE_SIZE)))
#else
#error "unsupported compiler"
#endif

#define PF_REQUIRE(...)                                  \
  PF_REQUIRE_IMPL(__VA_ARGS__,                           \
                  PF_REQUIRE_IMPL_EXPR_MSG_FAIL_HANDLER, \
                  PF_REQUIRE_IMPL_EXPR_MSG,              \
                  PF_REQUIRE_IMPL_EXPR_ONLY)(__VA_ARGS__)

#define PF_REQUIRE_ASSUME(...)                                         \
  PF_REQUIRE_ASSUME_IMPL(__VA_ARGS__,                                  \
                         PF_REQUIRE_ASSUME_IMPL_EXPR_MSG_FAIL_HANDLER, \
                         PF_REQUIRE_ASSUME_IMPL_EXPR_MSG,              \
                         PF_REQUIRE_ASSUME_IMPL_EXPR_ONLY)(__VA_ARGS__)

#define PF_REQUIRE_IMPL(_1, _2, _3, NAME, ...) NAME
#define PF_REQUIRE_ASSUME_IMPL(_1, _2, _3, NAME, ...) NAME

#ifdef PF_SUBMODULE_REQUIRE_FAIL_HANDLER
#define PF_REQUIRE_IMPL_EXPR_ONLY(expr) \
  pf::require<PF_SUBMODULE_REQUIRE_FAIL_HANDLER>(expr)

#define PF_REQUIRE_IMPL_EXPR_MSG(expr, msg) \
  pf::require<PF_SUBMODULE_REQUIRE_FAIL_HANDLER>(expr, msg)
#elif defined(PF_MODULE_REQUIRE_FAIL_HANDLER)
#define PF_REQUIRE_IMPL_EXPR_ONLY(expr) pf::require<PF_MODULE_REQUIRE_FAIL_HANDLER>(expr)

#define PF_REQUIRE_IMPL_EXPR_MSG(expr, msg) \
  pf::require<PF_MODULE_REQUIRE_FAIL_HANDLER>(expr, msg)
#elif defined(PF_GLOBAL_REQUIRE_FAIL_HANDLER)
#define PF_REQUIRE_IMPL_EXPR_ONLY(expr) pf::require<PF_GLOBAL_REQUIRE_FAIL_HANDLER>(expr)

#define PF_REQUIRE_IMPL_EXPR_MSG(expr, msg) \
  pf::require<PF_GLOBAL_REQUIRE_FAIL_HANDLER>(expr, msg)
#else
#define PF_REQUIRE_IMPL_EXPR_ONLY(expr) pf::require(expr)

#define PF_REQUIRE_IMPL_EXPR_MSG(expr, msg) pf::require(expr, msg)
#endif /* PF_SUBMODULE_REQUIRE_FAIL_HANDLER */

#define PF_REQUIRE_IMPL_EXPR_MSG_FAIL_HANDLER(expr, msg, fail_handler) \
  pf::require<fail_handler>(expr, msg)

// REQUIRE_ASSUME implementations (with [[assume]])

#define PF_ASSUME(expr)                          \
  do {                                           \
    const bool pf_impl_assume_temp_var = (expr); \
    [[assume(pf_impl_assume_temp_var)]];         \
  } while (0)

#define PF_REQUIRE_ASSUME_IMPL_EXPR_ONLY(expr) \
  do {                                         \
    PF_REQUIRE_IMPL_EXPR_ONLY(expr);           \
    PF_ASSUME(expr);                           \
  } while (0)

#define PF_REQUIRE_ASSUME_IMPL_EXPR_MSG(expr, msg) \
  do {                                             \
    PF_REQUIRE_IMPL_EXPR_MSG(expr, msg);           \
    PF_ASSUME(expr);                               \
  } while (0)

#define PF_REQUIRE_ASSUME_IMPL_EXPR_MSG_FAIL_HANDLER(expr, msg, fail_handler) \
  do {                                                                        \
    PF_REQUIRE_IMPL_EXPR_MSG_FAIL_HANDLER(expr, msg, fail_handler);           \
    PF_ASSUME(expr);                                                          \
  } while (0)

#define PF_READONLY_VAR(type, name, accessor_name, default_val) \
private:                                                        \
  type name{default_val};                                       \
                                                                \
public:                                                         \
  [[nodiscard]] constexpr const type& accessor_name() const PF_NOEXCEPT { return name; }

#ifdef _MSC_VER
#define PF_FUNC_INFO __FUNCSIG__
#elif defined(__GNUC__) || defined(__clang__)
#define PF_FUNC_INFO __PRETTY_FUNCTION__
#else
#error "unsupported compiler"
#endif

#define PF_CHECK_ERR_POLICY(policy, cond, ...) \
  do {                                         \
    if constexpr (policy::enabled) {           \
      if (cond) {                              \
        return policy::fail(__VA_ARGS__);      \
      }                                        \
    }                                          \
  } while (0)

#define PF_DELETE_COPY_CONSTRUCTOR(__type) \
  __type(const __type&) = delete;          \
  __type& operator=(const __type&) = delete

#define PF_DELETE_MOVE_CONSTRUCTOR(__type) \
  __type(__type&&) = delete;               \
  __type& operator=(__type&&) = delete

#define PF_DEFAULT_COPY_CONSTRUCTOR(__type) \
  __type(const __type&) = default;          \
  __type& operator=(const __type&) = default

#define PF_DEFAULT_MOVE_CONSTRUCTOR(__type) \
  __type(__type&&) = default;               \
  __type& operator=(__type&&) = default

#ifdef PIXELFORGE_TEST
#define PF_TEST_EXPORT export
#else
#define PF_TEST_EXPORT
#endif

#if defined(__clang__)
#define PF_GSL_POINTER [[gsl::Pointer]]
#define PF_GSL_OWNER(T) [[gsl::Owner(T)]]
#define PF_LIFETIMEBOUND [[clang::lifetimebound]]
#elif defined(_MSC_VER)
#define PF_GSL_POINTER
#define PF_GSL_OWNER(T)
#define PF_LIFETIMEBOUND [[msvc::lifetimebound]]
#else
#define PF_GSL_POINTER
#define PF_GSL_OWNER(T)
#define PF_LIFETIMEBOUND
#endif

#endif /* PIXELFORGE_CORE_MACROS_HPP */
