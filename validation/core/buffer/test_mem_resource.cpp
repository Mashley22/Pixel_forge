#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory_resource>
#include <new>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;

namespace pf::mem {

namespace {

struct Dummy {
  Buffer
  allocate(std::size_t, std::size_t = 0) {
    return {};
  }

  void
  deallocate(Buffer) {}
};

struct OwningDummy {
  Buffer
  allocate(std::size_t, std::size_t = 0) {
    return {};
  }

  void
  deallocate(Buffer) {}

  bool
  is_known_to(const Buffer&) const {
    return true;
  }
};

class RecordingResource final : public std::pmr::memory_resource {
public:
  std::size_t allocated_size{0};
  std::size_t allocated_alignment{0};
  std::size_t deallocated_size{0};
  std::size_t deallocated_alignment{0};
  void* allocated_ptr{nullptr};
  void* deallocated_ptr{nullptr};

private:
  [[nodiscard]] void*
  do_allocate(std::size_t bytes, std::size_t alignment) override {
    allocated_size = bytes;
    allocated_alignment = alignment;
    allocated_ptr = ::operator new(bytes, std::align_val_t{alignment});
    return allocated_ptr;
  }

  void
  do_deallocate(void* ptr, std::size_t bytes, std::size_t alignment) override {
    deallocated_ptr = ptr;
    deallocated_size = bytes;
    deallocated_alignment = alignment;
    // the alignment the adapter recovers from the pointer can be larger than
    // the alignment allocate was asked for, so free with the recorded one
    ::operator delete(ptr, bytes, std::align_val_t{allocated_alignment});
  }

  [[nodiscard]] bool
  do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
    return this == &other;
  }
};

}

constexpr bool
resource_ref_is_constexpr() {
  Dummy dummy{};
  ResourceRef<Dummy> ref{dummy};
  const ResourceRef<Dummy>& cref = ref;
  return &ref.get() == &dummy && &cref.get() == &dummy &&
         !is_known_to(dummy, Buffer::null()) && !is_interoperable_resource(dummy, dummy);
}

static_assert(resource_ref_is_constexpr());

PF_TEST_CASE("constexpr resource wrappers", "[core][mem][resource]") {
  constexpr std::pmr::memory_resource* null_resource = nullptr;
  constexpr std_memory_resource_adapter<std::pmr::memory_resource> adapter{null_resource};
  static_assert(adapter.is_null());
}

PF_TEST_CASE("non-PMR resources are not interoperable by default",
             "[core][mem][resource]") {
  STATIC_REQUIRE(Resource_c<std_memory_resource_adapter<std::pmr::memory_resource>>);
  STATIC_REQUIRE(
      Resource_c<std_memory_resource_adapter<std::pmr::monotonic_buffer_resource>>);

  REQUIRE_FALSE(is_interoperable_resource(Dummy{}, Dummy{}));
  REQUIRE_FALSE(is_interoperable_resource(
      Dummy{}, std_memory_resource_adapter<std::pmr::monotonic_buffer_resource>{}));
}

PF_TEST_CASE("std memory resource adapter preserves allocation metadata",
             "[core][mem][resource]") {
  RecordingResource resource;
  std_memory_resource_adapter<RecordingResource> adapter{&resource};
  STATIC_REQUIRE(Resource_c<decltype(adapter)>);
  STATIC_REQUIRE(NullableResource_c<decltype(adapter)>);

  constexpr std::size_t size = 40;
  constexpr std::size_t alignment = 64;
  const Buffer buffer = adapter.allocate(size, alignment);

  REQUIRE_FALSE(adapter.is_null());
  REQUIRE(buffer.data == resource.allocated_ptr);
  REQUIRE(buffer.size == size);
  REQUIRE(resource.allocated_size == size);
  REQUIRE(resource.allocated_alignment == alignment);

  adapter.deallocate(buffer);

  REQUIRE(resource.deallocated_ptr == resource.allocated_ptr);
  REQUIRE(resource.deallocated_size == size);
  REQUIRE(std::has_single_bit(resource.deallocated_alignment));

  // a manual alignment that is not a power of two is rejected before it can
  // reach the resource
  const Buffer second = adapter.allocate(size, alignment);
  const void* last_deallocated = resource.deallocated_ptr;
  REQUIRE_PF_REQUIRE_FAIL(adapter.deallocate(second, alignment + 8));

  // so is one the pointer does not satisfy: an interior pointer of an over
  // aligned array is always 8 mod 64, a plain stack object can land on any
  // 16 byte multiple depending on the environment and the call stack layout
  alignas(alignment) std::array<std::byte, alignment> backing{};
  const Buffer misaligned{.data = backing.data() + 8, .size = 8};
  REQUIRE_PF_REQUIRE_FAIL(adapter.deallocate(misaligned, alignment));

  // and a null buffer is rejected too
  REQUIRE_PF_REQUIRE_FAIL(adapter.deallocate(Buffer::null(), alignment));

  // the resource saw none of the rejected calls
  REQUIRE(resource.deallocated_ptr == last_deallocated);
  REQUIRE(resource.deallocated_size == size);

  // deallocating with the alignment handed in manually reports exactly the
  // alignment the caller gave
  adapter.deallocate(second, alignment);

  REQUIRE(resource.deallocated_ptr == resource.allocated_ptr);
  REQUIRE(resource.deallocated_size == size);
  REQUIRE(resource.deallocated_alignment == alignment);
}

PF_TEST_CASE("default constructed std memory resource adapter is null",
             "[core][mem][resource]") {
  std_memory_resource_adapter<std::pmr::memory_resource> adapter{};

  REQUIRE(adapter.is_null());
  REQUIRE_PF_REQUIRE_FAIL(adapter.allocate(1));
}

PF_TEST_CASE("std memory resource adapters compare their underlying resources",
             "[core][mem][resource]") {
  RecordingResource resource;
  RecordingResource other_resource;
  std_memory_resource_adapter<RecordingResource> typed{&resource};
  std_memory_resource_adapter<std::pmr::memory_resource> base{&resource};
  std_memory_resource_adapter<std::pmr::memory_resource> other{&other_resource};

  REQUIRE(is_interoperable_resource(typed, base));
  REQUIRE(is_interoperable_resource(base, typed));
  REQUIRE_FALSE(is_interoperable_resource(base, other));
}

PF_TEST_CASE("resources report buffer ownership when supported",
             "[core][mem][resource]") {
  STATIC_REQUIRE_FALSE(IsKnownTo_c<Dummy>);
  STATIC_REQUIRE_FALSE(is_owning_resource_v<Dummy>);

  RecordingResource resource;
  std_memory_resource_adapter<RecordingResource> adapter{&resource};
  STATIC_REQUIRE_FALSE(IsKnownTo_c<decltype(adapter)>);

  Dummy dummy{};
  const Buffer buffer{};
  REQUIRE_FALSE(is_known_to(dummy, buffer));
  REQUIRE_FALSE(is_known_to(dummy, buffer));
}

PF_TEST_CASE("owning resources report buffer ownership", "[core][mem][resource]") {
  STATIC_REQUIRE(IsKnownTo_c<OwningDummy>);
  STATIC_REQUIRE(is_owning_resource_v<OwningDummy>);

  OwningDummy owner{};
  const Buffer buffer{};
  REQUIRE(is_known_to(owner, buffer));
  REQUIRE(is_known_to(owner, buffer));

  ResourceRef<OwningDummy> ref{owner};
  STATIC_REQUIRE(IsKnownTo_c<ResourceRef<OwningDummy>>);
  REQUIRE(ref.is_known_to(buffer));
}

}
