#include <cstdint>
#include <memory>
#include <type_traits>
#include <vector>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;

namespace pf {

namespace {

struct TestStruct {
  int value = 42;
  constexpr int
  getValue() const {
    return value;
  }
  constexpr void
  setValue(int v) {
    value = v;
  }
};

struct Base {
  int value = 7;
  constexpr int
  getValue() const {
    return value;
  }
};

struct Derived : Base {};

constexpr bool
nonNullBasicConstexpr() {
  int x = 5;
  NonNull<int*> nn(&x);
  return *nn == 5 && static_cast<int*>(nn) == &x;
}
static_assert(nonNullBasicConstexpr());

constexpr bool
nonNullImplicitCast() {
  int x = 10;
  NonNull<int*> nn(&x);
  int* raw = nn; // implicit
  return raw == &x;
}
static_assert(nonNullImplicitCast());

constexpr bool
nonNullOperatorArrow() {
  TestStruct obj;
  NonNull<TestStruct*> nn(&obj);
  return nn->getValue() == 42;
}
static_assert(nonNullOperatorArrow());

constexpr bool
nonNullConstConversion() {
  int x = 5;
  NonNull<int*> nn(&x);
  NonNull<const int*> cnn = nn;
  return *cnn == 5 && cnn.get() == &x;
}
static_assert(nonNullConstConversion());

constexpr bool
nonNullVoidConversion() {
  int x = 5;
  NonNull<int*> nn(&x);
  NonNull<void*> vnn = nn;
  NonNull<const void*> cvnn = nn;
  return vnn.get() == &x && cvnn.get() == &x;
}
static_assert(nonNullVoidConversion());

template <typename T>
concept Dereferenceable_c = requires(T ptr) { *ptr; };

template <typename T>
concept ArrowAccessible_c = requires(T ptr) { ptr.operator->(); };

static_assert(Dereferenceable_c<NonNull<int*>>);
static_assert(ArrowAccessible_c<NonNull<int*>>);
static_assert(!Dereferenceable_c<NonNull<void*>>);
static_assert(!ArrowAccessible_c<NonNull<void*>>);

} // namespace anon
  //
PF_TEST_CASE("pointer_cast", "[core][pointer]") {
  int val = 42;
  void* ptr = &val;

  int* int_ptr = pointer_cast<int*>(ptr);
  REQUIRE(int_ptr == &val);

  void* void_ptr = pointer_cast<void*>(int_ptr);
  REQUIRE(void_ptr == ptr);

  std::uintptr_t addr = pointer_cast<std::uintptr_t>(ptr);
  REQUIRE(addr == reinterpret_cast<std::uintptr_t>(ptr));

  int* back = pointer_cast<int*>(addr);
  REQUIRE(back == &val);

  void* null_ptr = nullptr;
  REQUIRE(pointer_cast<void*>(null_ptr) == nullptr);
  REQUIRE(pointer_cast<std::uintptr_t>(null_ptr) == 0);
}

PF_TEST_CASE("is_aligned", "[core][pointer]") {
  alignas(16) std::array<std::byte, 32> buf16{};
  alignas(8) std::array<std::byte, 32> buf8{};
  alignas(4) std::array<std::byte, 32> buf4{};

  REQUIRE(is_aligned<std::max_align_t>(buf16.data()));
  REQUIRE(is_aligned<int64_t>(buf16.data()));
  REQUIRE(is_aligned<int>(buf16.data()));

  REQUIRE(is_aligned<int64_t>(buf8.data()));

  REQUIRE(is_aligned<int>(buf4.data()));

  REQUIRE(is_aligned<int>(reinterpret_cast<char*>(buf4.data())));
  REQUIRE(is_aligned<int>(reinterpret_cast<unsigned char*>(buf4.data())));
  REQUIRE(is_aligned<int>(buf4.data()));
}

PF_TEST_CASE("basic construction and access", "[core][pointers][NonNull]") {
  SECTION("Construct from raw pointer") {
    int value = 42;
    NonNull<int*> nn(&value);
    REQUIRE(*nn == 42);
  }

  SECTION("Dereference operator") {
    int value = 100;
    NonNull<int*> nn(&value);
    REQUIRE(*nn == 100);
    *nn = 200;
    REQUIRE(value == 200);
  }

  SECTION("Member access operator") {
    TestStruct obj;
    NonNull<TestStruct*> nn(&obj);
    REQUIRE(nn->getValue() == 42);
    nn->setValue(100);
    REQUIRE(obj.getValue() == 100);
  }

  SECTION("Implicit conversion to pointer") {
    int value = 50;
    NonNull<int*> nn(&value);
    int* raw = nn; // implicit
    REQUIRE(raw == &value);
  }
}

PF_TEST_CASE("explicit from() factory", "[core][utils][NonNull]") {
  int value = 42;
  NonNull<int*> nn = NonNull<int*>::from(&value);
  REQUIRE(*nn == 42);
  REQUIRE(static_cast<int*>(nn) == &value);
}

PF_TEST_CASE("NonNull copy and move semantics", "[core][utils][NonNull]") {
  SECTION("Copy construction") {
    int value = 42;
    NonNull<int*> nn1(&value);
    NonNull<int*> nn2(nn1);
    REQUIRE(static_cast<int*>(nn2) == static_cast<int*>(nn1));
  }

  SECTION("Move construction") {
    int value = 42;
    NonNull<int*> nn1(&value);
    NonNull<int*> nn2(std::move(nn1));
    REQUIRE(static_cast<int*>(nn2) == &value);
  }

  SECTION("Copy assignment") {
    int a = 1, b = 2;
    NonNull<int*> nn1(&a);
    NonNull<int*> nn2(&b);
    nn2 = nn1;
    REQUIRE(static_cast<int*>(nn2) == &a);
  }

  SECTION("Move assignment") {
    int a = 1, b = 2;
    NonNull<int*> nn1(&a);
    NonNull<int*> nn2(&b);
    nn2 = std::move(nn1);
    REQUIRE(static_cast<int*>(nn2) == &a);
  }
}

PF_TEST_CASE("NonNull in containers", "[core][utils][NonNull]") {
  SECTION("vector of NonNull") {
    std::vector<NonNull<int*>> vec;
    int a = 1, b = 2, c = 3;
    vec.push_back(NonNull<int*>(&a));
    vec.push_back(NonNull<int*>(&b));
    vec.push_back(NonNull<int*>(&c));

    REQUIRE(vec.size() == 3);
    REQUIRE(*vec[0] == 1);
    REQUIRE(*vec[1] == 2);
    REQUIRE(*vec[2] == 3);
  }
}

PF_TEST_CASE("NonNull size and layout", "[core][utils][NonNull]") {
  REQUIRE(sizeof(NonNull<int*>) == sizeof(int*));
  REQUIRE(alignof(NonNull<int*>) == alignof(int*));
}

PF_TEST_CASE("NonNull const correctness", "[core][utils][NonNull]") {
  SECTION("NonNull to const T*") {
    int value = 42;
    NonNull<const int*> nn(&value);
    REQUIRE(*nn == 42);
  }

  SECTION("Const NonNull") {
    int value = 42;
    const NonNull<int*> nn(&value);
    REQUIRE(*nn == 42);
    REQUIRE(static_cast<int*>(nn) == &value);
  }
}

PF_TEST_CASE("NonNull implicit pointer conversions", "[core][pointers][NonNull]") {
  SECTION("Qualification conversion") {
    int value = 42;
    NonNull<int*> nn(&value);
    NonNull<const int*> cnn = nn;
    REQUIRE(*cnn == 42);
    REQUIRE(cnn.get() == &value);
    cnn = nn;
    REQUIRE(cnn.get() == &value);
  }

  SECTION("Derived to base conversion") {
    Derived derived;
    NonNull<Derived*> nn(&derived);
    NonNull<Base*> base = nn;
    REQUIRE(base->getValue() == 7);
    REQUIRE(base.get() == static_cast<Base*>(&derived));
  }

  SECTION("Void pointer conversion") {
    int value = 42;
    NonNull<int*> nn(&value);
    NonNull<void*> vnn = nn;
    NonNull<const void*> cvnn = nn;
    REQUIRE(vnn.get() == &value);
    REQUIRE(cvnn.get() == &value);
    REQUIRE(static_cast<void*>(vnn) == &value);
  }

  SECTION("Disallowed conversions") {
    static_assert(!std::is_convertible_v<NonNull<const int*>, NonNull<int*>>);
    static_assert(!std::is_convertible_v<NonNull<Base*>, NonNull<Derived*>>);
    static_assert(!std::is_convertible_v<NonNull<int*>, NonNull<Base*>>);
  }
}

PF_TEST_CASE("pointer_cast with NonNull", "[core][pointers][NonNull]") {
  int value = 42;
  NonNull<int*> nn(&value);

  SECTION("NonNull to raw pointer-like") {
    REQUIRE(pointer_cast<int*>(nn) == &value);
    REQUIRE(pointer_cast<const int*>(nn) == &value);
    REQUIRE(pointer_cast<void*>(nn) == &value);
    REQUIRE(pointer_cast<std::byte*>(nn) == reinterpret_cast<std::byte*>(&value));
    REQUIRE(pointer_cast<std::uintptr_t>(nn) == reinterpret_cast<std::uintptr_t>(&value));
  }

  SECTION("NonNull to NonNull") {
    NonNull<const int*> cnn = pointer_cast<NonNull<const int*>>(nn);
    REQUIRE(cnn.get() == &value);
    NonNull<std::byte*> bnn = pointer_cast<NonNull<std::byte*>>(nn);
    REQUIRE(bnn.get() == reinterpret_cast<std::byte*>(&value));
    NonNull<void*> vnn = pointer_cast<NonNull<void*>>(nn);
    REQUIRE(vnn.get() == &value);
    NonNull<int*> back = pointer_cast<NonNull<int*>>(bnn);
    REQUIRE(back.get() == &value);
  }

  SECTION("Raw to NonNull") {
    void* raw = &value;
    NonNull<int*> nn2 = pointer_cast<NonNull<int*>>(raw);
    REQUIRE(nn2.get() == &value);
  }

  SECTION("Null raw input fails NonNull invariant") {
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
    const std::uintptr_t zero = 0;
    REQUIRE_THROWS_AS(pointer_cast<NonNull<int*>>(zero), RequireFail);
#endif
  }
}

} // namespace pf
