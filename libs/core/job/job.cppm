module;

#include <array>
#include <concepts>
#include <cstddef>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:job;

import :buffer;
import :log.logger_ref;
import :require;

export namespace pf {

/**
 *@brief Lean job record: one invoke function pointer plus a caller-managed
 *       payload region.
 *
 * The record is a trivial type and owns nothing, so jobs live in
 * caller-provided storage. The payload region is the user's to shape:
 * craft() type-erases a callable into it, or any object up to
 * payload_bytes may be placement-new'ed and driven by a hand-written
 * invoke. The invoker supplies the logger reference at run time; it is
 * never stored in the payload.
 */
struct PF_CACHE_LINE_ALIGN_VAR Job {
  using invoke_fn = void (*)(Job&, const log::LoggerRef&) PF_NOEXCEPT;

  static constexpr std::size_t payload_bytes = PF_CACHE_LINE_SIZE - sizeof(invoke_fn);

  invoke_fn invoke;
  std::array<std::byte, payload_bytes> payload_storage;

  Job() PF_NOEXCEPT = default;

  /**
   *@brief Typed payload access from within an invoke function
   *
   * A T object must occupy the payload region (placement-new or craft).
   */
  template <typename T>
  [[nodiscard]] T&
  payload_as() PF_NOEXCEPT PF_LIFETIMEBOUND {
    // NOLINTNEXTLINE(bugprone-casting-through-void) — keeps -Wcast-align quiet
    return *std::launder(static_cast<T*>(static_cast<void*>(payload_storage.data())));
  }

  /**
   *@brief Non-owning mutable view over the payload region
   */
  [[nodiscard]] Buffer
  payload() PF_NOEXCEPT PF_LIFETIMEBOUND {
    return Buffer::from_type(std::span{payload_storage});
  }

  /**
   *@brief Non-owning read-only view over the payload region
   */
  [[nodiscard]] BufferView
  payload() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return BufferView::from_type(std::span{payload_storage});
  }

  /**
   *@brief Invoke the job once with the invoker's logger
   *
   * craft'ed jobs destroy their payload here; the payload region may be
   * re-crafted afterwards.
   */
  void
  run(const log::LoggerRef& logger) PF_NOEXCEPT {
    PF_REQUIRE(invoke != nullptr);
    invoke(*this, logger);
  }

  /**
   *@brief Type-erase a callable taking a LoggerRef into the payload region
   */
  template <typename CallableT>
  [[nodiscard]] static Job
  craft(CallableT&& fn) PF_NOEXCEPT {
    using fn_t = std::decay_t<CallableT>;
    static_assert(std::invocable<fn_t&, const log::LoggerRef&>,
                  "callable must accept the invoker's LoggerRef");
    static_assert(sizeof(fn_t) <= payload_bytes, "callable exceeds payload region");
    static_assert(alignof(fn_t) <= alignof(Job), "callable alignment exceeds Job");
    // craft hands the job back by value, so a byte-copied payload would
    // never run its destructor in the destination slot.
    static_assert(std::is_trivially_destructible_v<fn_t>,
                  "craft'ed callables must be trivially destructible");

    Job job{};
    ::new (static_cast<void*>(job.payload_storage.data()))
        fn_t(std::forward<CallableT>(fn));
    job.invoke = [](Job& self, const log::LoggerRef& logger) PF_NOEXCEPT {
      fn_t& callable = self.payload_as<fn_t>();
      callable(logger);
      callable.~fn_t();
    };
    return job;
  }
};

static_assert(std::is_trivially_default_constructible_v<Job>);
static_assert(std::is_trivially_copyable_v<Job>);
static_assert(sizeof(Job) == PF_CACHE_LINE_SIZE);
static_assert(alignof(Job) == PF_CACHE_LINE_SIZE);

}
