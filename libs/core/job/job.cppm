module;

#include <array>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:job;

import :buffer;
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
 * invoke.
 */
struct PF_CACHE_LINE_ALIGN_VAR Job {
  using invoke_fn = void (*)(Job&) PF_NOEXCEPT;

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
  payload_as() PF_NOEXCEPT {
    // NOLINTNEXTLINE(bugprone-casting-through-void) — keeps -Wcast-align quiet
    return *std::launder(static_cast<T*>(static_cast<void*>(payload_storage.data())));
  }

  /**
   *@brief Non-owning mutable view over the payload region
   */
  [[nodiscard]] Buffer
  payload() PF_NOEXCEPT {
    return Buffer::from(payload_storage.data(), payload_storage.size());
  }

  /**
   *@brief Non-owning read-only view over the payload region
   */
  [[nodiscard]] BufferView
  payload() const PF_NOEXCEPT {
    return BufferView::from(payload_storage.data(), payload_storage.size());
  }

  /**
   *@brief Invoke the job once
   *
   * craft'ed jobs destroy their payload here; the payload region may be
   * re-crafted afterwards.
   */
  void
  run() PF_NOEXCEPT {
    PF_REQUIRE(invoke != nullptr);
    invoke(*this);
  }

  /**
   *@brief Type-erase a callable into the payload region
   */
  template <typename CallableT>
  [[nodiscard]] static Job
  craft(CallableT&& fn) PF_NOEXCEPT {
    using fn_t = std::decay_t<CallableT>;
    static_assert(sizeof(fn_t) <= payload_bytes, "callable exceeds payload region");
    static_assert(alignof(fn_t) <= alignof(Job), "callable alignment exceeds Job");
    // craft hands the job back by value, so a byte-copied payload would
    // never run its destructor in the destination slot.
    static_assert(std::is_trivially_destructible_v<fn_t>,
                  "craft'ed callables must be trivially destructible");

    Job job{};
    ::new (static_cast<void*>(job.payload_storage.data()))
        fn_t(std::forward<CallableT>(fn));
    job.invoke = [](Job& self) PF_NOEXCEPT {
      fn_t& callable = self.payload_as<fn_t>();
      callable();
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
