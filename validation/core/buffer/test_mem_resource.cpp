#include <bit>
#include <cstddef>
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
  // the alignment is recovered from the pointer, so it is a power of two that
  // the pointer satisfies and at least the alignment allocate was asked for
  REQUIRE(resource.deallocated_alignment >= alignment);
  REQUIRE(std::has_single_bit(resource.deallocated_alignment));
  REQUIRE(resource.deallocated_alignment % alignment == 0);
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

}
