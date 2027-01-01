#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.core;

namespace pf {

PF_TEST_CASE("constexpr buffer conversion", "[core][Buffer]") {
  constexpr Buffer buffer{.data = nullptr, .size = 4};
  constexpr BufferView view = buffer;

  static_assert(view.data == nullptr);
  static_assert(view.size == buffer.size);
}

PF_TEST_CASE("Construction", "[core][Buffer]") {
  Buffer buf{};
  REQUIRE(buf.data == nullptr);
  REQUIRE(buf.size == 0);

  std::array<std::byte, 64> storage{};
  Buffer buf16{.data = storage.data(), .size = storage.size()};
  REQUIRE(buf16.data == storage.data());
  REQUIRE(buf16.size == storage.size());
}

PF_TEST_CASE("from_type", "[core][Buffer]") {
  int value = 7;
  const Buffer buf = Buffer::from_type(&value);
  REQUIRE(buf.data == reinterpret_cast<std::byte*>(&value));
  REQUIRE(buf.size == sizeof(int));

  const int const_value = 9;
  const BufferView view = BufferView::from_type(&const_value);
  REQUIRE(view.data == reinterpret_cast<const std::byte*>(&const_value));
  REQUIRE(view.size == sizeof(int));

  std::array<int, 4> values{1, 2, 3, 4};
  const Buffer sized = Buffer::from_type(values.data(), 2);
  REQUIRE(sized.data == reinterpret_cast<std::byte*>(values.data()));
  REQUIRE(sized.size == 2 * sizeof(int));

  const std::span<int> values_span{values};
  const Buffer from_span = Buffer::from_type(values_span);
  REQUIRE(from_span.data == reinterpret_cast<std::byte*>(values.data()));
  REQUIRE(from_span.size == values_span.size_bytes());

  const Buffer sized_span = Buffer::from_type(values_span, 2);
  REQUIRE(sized_span.data == reinterpret_cast<std::byte*>(values.data()));
  REQUIRE(sized_span.size == 2 * sizeof(int));

  const std::span<const int> const_span{values};
  const BufferView const_view = BufferView::from_type(const_span);
  REQUIRE(const_view.data == reinterpret_cast<const std::byte*>(values.data()));
  REQUIRE(const_view.size == const_span.size_bytes());
}

PF_TEST_CASE("BufferSpec checks size and alignment", "[core][Buffer]") {
  alignas(64) std::array<std::byte, 128> storage{};
  constexpr BufferSpec spec{.size = 64, .alignment = 64};

  CHECK_FALSE(spec.is_satisfied_by(Buffer::null()));
  CHECK_FALSE(spec.is_satisfied_by(Buffer::from(storage.data(), spec.size - 1)));
  CHECK_FALSE(spec.is_satisfied_by(Buffer::from(storage.data() + 1, storage.size() - 1)));
  CHECK(spec.is_satisfied_by(Buffer::from(storage.data(), spec.size)));
  CHECK(spec.is_satisfied_by(Buffer::from(storage.data(), storage.size())));
  REQUIRE_PF_REQUIRE_FAIL((BufferSpec{.size = 64, .alignment = 0}.is_satisfied_by(
      Buffer::from(storage.data(), storage.size()))));
  REQUIRE_PF_REQUIRE_FAIL((BufferSpec{.size = 64, .alignment = 3}.is_satisfied_by(
      Buffer::from(storage.data(), storage.size()))));
}

PF_TEST_CASE("as_objects", "[core][Buffer][ObjectStorage]") {
  alignas(std::max_align_t) std::array<std::byte, 64> storage{};
  Buffer buf{.data = storage.data(), .size = storage.size()};

  SECTION("success") {
    constexpr std::size_t valid_obj_count = 10;
    static_assert(valid_obj_count * sizeof(int) < storage.size());
    ObjectStorage<int> objs = buf.as_objects<int>(valid_obj_count);
    REQUIRE(objs.size == valid_obj_count);
    REQUIRE(objs.data == reinterpret_cast<int*>(storage.data()));
  }

  SECTION("alignment error") {
    constexpr std::size_t misalignAmount = 5;
    Buffer misalignedBuf{.data = storage.data() + misalignAmount,
                         .size = storage.size() - misalignAmount};

    REQUIRE_THROWS_AS(misalignedBuf.as_objects<long long>(1), Buffer::AlignmentError);

    try {
      [[maybe_unused]] auto _ = misalignedBuf.as_objects<long long>(1);
      REQUIRE(false);
    } catch (const Buffer::AlignmentError& e) {
      REQUIRE(e.required_alignment == alignof(long long));
      REQUIRE(e.ptr_val == reinterpret_cast<std::uintptr_t>(misalignedBuf.data));
    }
  }

  SECTION("size error") {
    constexpr std::size_t tooManyObjs = 10000;
    static_assert(tooManyObjs * sizeof(int) > storage.size());
    REQUIRE_THROWS_AS(buf.as_objects<int>(tooManyObjs), Buffer::SizeError);
    try {
      [[maybe_unused]] auto _ = buf.as_objects<int>(tooManyObjs);
      REQUIRE(false);
    } catch (const Buffer::SizeError& e) {
      REQUIRE(e.buffer_size == storage.size());
      REQUIRE(e.num_objects == tooManyObjs);
      REQUIRE(e.object_size == sizeof(int));
    }
  }

  SECTION("object count whose byte size would overflow") {
    // one past the largest count whose byte size fits: the byte count wraps to
    // zero, so a multiplication based check would accept it
    constexpr std::size_t overflowObjCount =
        std::numeric_limits<std::size_t>::max() / sizeof(int) + 1;
    static_assert(overflowObjCount * sizeof(int) < overflowObjCount);

    REQUIRE_THROWS_AS(buf.as_objects<int>(overflowObjCount), Buffer::SizeError);
    try {
      [[maybe_unused]] auto _ = buf.as_objects<int>(overflowObjCount);
      REQUIRE(false);
    } catch (const Buffer::SizeError& e) {
      REQUIRE(e.buffer_size == storage.size());
      REQUIRE(e.num_objects == overflowObjCount);
      REQUIRE(e.object_size == sizeof(int));
    }
  }
}

PF_TEST_CASE("as_objects_unchecked", "[core][Buffer][ObjectStorage]") {
  alignas(std::max_align_t) std::array<std::byte, 64> storage{};
  Buffer buf{.data = storage.data(), .size = storage.size()};

  SECTION("success") {
    constexpr std::size_t valid_obj_count = 10;
    static_assert(valid_obj_count * sizeof(int) < storage.size());
    ObjectStorage<int> objs = buf.as_objects_unchecked<int>(valid_obj_count);
    REQUIRE(objs.size == valid_obj_count);
    REQUIRE(objs.data == reinterpret_cast<int*>(storage.data()));
  }

  SECTION("buffer too small") {
    constexpr std::size_t tooManyObjs = 1000;
    static_assert(tooManyObjs * sizeof(int) > storage.size());
#ifndef NDEBUG
    REQUIRE_PF_REQUIRE_FAIL(buf.as_objects_unchecked<int>(tooManyObjs));
#else
    auto obj_storage = buf.as_objects_unchecked<int>(tooManyObjs);
    REQUIRE(obj_storage.data == buf.data);
    REQUIRE(obj_storage.size == tooManyObjs);
#endif
  }

  SECTION("object count whose byte size would overflow") {
    constexpr std::size_t overflowObjCount =
        std::numeric_limits<std::size_t>::max() / sizeof(int) + 1;
    static_assert(overflowObjCount * sizeof(int) < overflowObjCount);
#ifndef NDEBUG
    REQUIRE_PF_REQUIRE_FAIL(buf.as_objects_unchecked<int>(overflowObjCount));
#else
    auto obj_storage = buf.as_objects_unchecked<int>(overflowObjCount);
    REQUIRE(obj_storage.data == buf.data);
    REQUIRE(obj_storage.size == overflowObjCount);
#endif
  }

  SECTION("misaligned buffer") {
    constexpr std::size_t misalignBy = 3;
    constexpr std::size_t smallObjNum = 1;
    static_assert(smallObjNum * sizeof(int) < storage.size());

    Buffer misalignedBuf{.data = storage.data() + misalignBy,
                         .size = storage.size() - misalignBy};

#ifndef NDEBUG
    REQUIRE_PF_REQUIRE_FAIL(misalignedBuf.as_objects_unchecked<int>(smallObjNum));
#else
    auto obj_storage = misalignedBuf.as_objects_unchecked<int>(smallObjNum);
    REQUIRE(obj_storage.data == misalignedBuf.data);
    REQUIRE(obj_storage.size == smallObjNum);
#endif
  }
}

PF_TEST_CASE("try_as_objects", "[core][Buffer][ObjectStorage]") {
  alignas(std::max_align_t) std::array<std::byte, 64> storage{};
  Buffer buf{.data = storage.data(), .size = storage.size()};

  SECTION("success") {
    constexpr std::size_t validObjCount = 10;
    static_assert(validObjCount * sizeof(int) < storage.size());

    std::optional<ObjectStorage<int>> result = buf.try_as_objects<int>(validObjCount);
    REQUIRE(result.has_value());
    REQUIRE(result.value().size == validObjCount);
    REQUIRE(result.value().data == storage.data());
  }

  SECTION("misaligned") {
    constexpr std::size_t misalignOffset = 1;
    Buffer misAlignedBuf{.data = storage.data() + misalignOffset,
                         .size = storage.size() - misalignOffset};
    REQUIRE(!misAlignedBuf.try_as_objects<int>(1).has_value());
  }

  SECTION("buffer too small") {
    constexpr std::size_t tooManyObjects = 1000;
    static_assert(tooManyObjects * sizeof(int) > storage.size());
    REQUIRE(!buf.try_as_objects<int>(tooManyObjects).has_value());
  }

  SECTION("object count whose byte size would overflow") {
    constexpr std::size_t overflowObjCount =
        std::numeric_limits<std::size_t>::max() / sizeof(int) + 1;
    static_assert(overflowObjCount * sizeof(int) < overflowObjCount);
    REQUIRE(!buf.try_as_objects<int>(overflowObjCount).has_value());
  }
}

PF_TEST_CASE("memcpy_host", "[core][Buffer]") {
  alignas(std::max_align_t) std::array<std::byte, 64> src_storage{};
  alignas(std::max_align_t) std::array<std::byte, 64> dst_storage{};

  // Fill source with a known pattern
  for (std::size_t i = 0; i < src_storage.size(); ++i) {
    src_storage[i] = static_cast<std::byte>(i);
  }

  SECTION("basic copy") {
    Buffer src{.data = src_storage.data(), .size = src_storage.size()};
    Buffer dst{.data = dst_storage.data(), .size = dst_storage.size()};

    Buffer result = memcpy_host(dst, src);

    REQUIRE(result.data == dst.data);
    REQUIRE(result.size == dst.size);
    REQUIRE(std::memcmp(dst_storage.data(), src_storage.data(), src_storage.size()) == 0);
  }

  SECTION("partial copy - destination larger than source") {
    Buffer src{.data = src_storage.data(), .size = 16};
    Buffer dst{.data = dst_storage.data(), .size = dst_storage.size()};

    Buffer result = memcpy_host(dst, src);

    REQUIRE(result.data == dst.data);
    REQUIRE(std::memcmp(dst_storage.data(), src_storage.data(), 16) == 0);
  }

  SECTION("null destination throws") {
    Buffer src{.data = src_storage.data(), .size = src_storage.size()};
    Buffer dst{.data = nullptr, .size = dst_storage.size()};

    REQUIRE_THROWS_AS(memcpy_host(dst, src), RequireFail);
  }

  SECTION("null source throws") {
    Buffer src{.data = nullptr, .size = src_storage.size()};
    Buffer dst{.data = dst_storage.data(), .size = dst_storage.size()};

    REQUIRE_THROWS_AS(memcpy_host(dst, src), RequireFail);
  }

  SECTION("destination too small throws") {
    Buffer src{.data = src_storage.data(), .size = src_storage.size()};
    Buffer dst{.data = dst_storage.data(), .size = 16};

    REQUIRE_THROWS_AS(memcpy_host(dst, src), RequireFail);
  }
}

}
