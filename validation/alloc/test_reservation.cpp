#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.alloc;
import PixelForge.core;

using pf::RequireFail;

PF_TEST_CASE("Reservation commit and access", "[alloc][reservation]") {
  using pf::alloc::PageSize;
  using pf::alloc::Protection;
  using pf::alloc::ProtectionFlags;
  using pf::alloc::Reservation;

  const std::size_t page_size = pf::alloc::native_page_size();

  SECTION("page granularity selection") {
    Reservation normal(page_size);
    CHECK(normal.page_size() == page_size);

    const std::size_t large = pf::alloc::large_page_size();
    Reservation large_reservation(page_size, 0, PageSize::large);
    const bool large_supported = large > page_size && std::has_single_bit(large);
    if (large_supported) {
      CHECK(large_reservation.page_size() == large);
      CHECK(large_reservation.alignment() == large);
      CHECK(reinterpret_cast<std::uintptr_t>(large_reservation.data()) % large == 0);
      pf::Buffer buffer = large_reservation.commit();
      REQUIRE(buffer.size == page_size);
      buffer.data[0] = std::byte{31};
      buffer.data[page_size - 1] = std::byte{32};
      CHECK(large_reservation.buffer().data[0] == std::byte{31});
      CHECK(large_reservation.buffer().data[page_size - 1] == std::byte{32});
      large_reservation.decommit();
      CHECK(large_reservation.commit().data[0] == std::byte{0});
    } else {
      CHECK(large_reservation.page_size() == page_size);
      CHECK(large_reservation.alignment() == page_size);
    }

    Reservation large_odd_size(page_size * 2 + 1, 0, PageSize::large);
    if (large_supported) {
      CHECK(large_odd_size.page_size() == large);
      CHECK(large_odd_size.alignment() == large);
      pf::Buffer buffer = large_odd_size.commit();
      REQUIRE(buffer.size == page_size * 2 + 1);
      buffer.data[page_size * 2] = std::byte{41};
      CHECK(large_odd_size.buffer().data[page_size * 2] == std::byte{41});

      Reservation large_explicit(page_size, page_size, PageSize::large);
      CHECK(large_explicit.page_size() == large);
      CHECK(large_explicit.alignment() == large);

      Reservation large_region(large * 2, 0, PageSize::large);
      REQUIRE_PF_REQUIRE_FAIL(large_region.commit(page_size, page_size));
      REQUIRE_PF_REQUIRE_FAIL(large_region.commit(0, page_size));
    } else {
      CHECK(large_odd_size.page_size() == page_size);
    }
  }

  SECTION("null reservation defaults") {
    Reservation reservation;
    CHECK(reservation.is_null());
    CHECK(reservation.size() == 0);
    CHECK(reservation.alignment() == 0);
    CHECK(reservation.page_size() == 0);
    CHECK(reservation.data() == nullptr);
    CHECK(reservation.buffer().is_null());
  }

  SECTION("invalid size and alignment throw") {
    REQUIRE_PF_REQUIRE_FAIL(Reservation(0));
    REQUIRE_PF_REQUIRE_FAIL(Reservation(page_size, 3));
  }

  SECTION("non-page-multiple size rounds backing") {
    Reservation reservation(page_size + 1);
    CHECK(reservation.size() == page_size + 1);
    pf::Buffer buffer = reservation.commit();
    REQUIRE(buffer.size == page_size + 1);
    buffer.data[page_size] = std::byte{17};
    CHECK(reservation.buffer().data[page_size] == std::byte{17});
  }

  SECTION("unaligned and out-of-range subranges throw") {
    Reservation reservation(page_size * 2);
    REQUIRE_PF_REQUIRE_FAIL(reservation.commit(page_size / 2, page_size));
    REQUIRE_PF_REQUIRE_FAIL(reservation.commit(0, page_size * 3));
    REQUIRE_PF_REQUIRE_FAIL(reservation.decommit(page_size, page_size * 2));
    REQUIRE_PF_REQUIRE_FAIL(
        reservation.protect(page_size / 2, page_size, ProtectionFlags(Protection::read)));
  }

  SECTION("operations on null reservation throw") {
    Reservation reservation;
    REQUIRE_PF_REQUIRE_FAIL(reservation.commit());
    REQUIRE_PF_REQUIRE_FAIL(reservation.commit_lazy());
    REQUIRE_PF_REQUIRE_FAIL(reservation.decommit());
    REQUIRE_PF_REQUIRE_FAIL(reservation.protect(ProtectionFlags(Protection::read)));
  }

  SECTION("ranged commit_lazy and protect") {
    Reservation reservation(page_size * 2);
    pf::Buffer second = reservation.commit_lazy(
        page_size, page_size, ProtectionFlags(Protection::read_write));
    CHECK(second.data == reservation.data() + page_size);
    second.data[0] = std::byte{25};
    reservation.protect(page_size, page_size, ProtectionFlags(Protection::read));
    CHECK(reservation.buffer().data[page_size] == std::byte{25});
  }

  SECTION("commit whole reservation") {
    Reservation reservation(page_size * 2);
    CHECK(!reservation.is_null());
    CHECK(reservation.size() == page_size * 2);
    CHECK(reservation.alignment() == page_size);
    CHECK(reservation.data() != nullptr);

    pf::Buffer buffer = reservation.commit();
    REQUIRE(buffer.size == page_size * 2);
    buffer.data[0] = std::byte{42};
    buffer.data[page_size * 2 - 1] = std::byte{7};
    CHECK(reservation.buffer().data[0] == std::byte{42});
    CHECK(reservation.buffer().data[page_size * 2 - 1] == std::byte{7});
  }

  SECTION("commit_lazy is accessible on first touch") {
    Reservation reservation(page_size);
    pf::Buffer buffer = reservation.commit_lazy();
    REQUIRE(buffer.size == page_size);
    buffer.data[0] = std::byte{9};
    CHECK(reservation.buffer().data[0] == std::byte{9});
  }

  SECTION("partial commit and decommit") {
    Reservation reservation(page_size * 2);
    pf::Buffer full = reservation.commit();
    full.data[0] = std::byte{11};
    full.data[page_size] = std::byte{22};

    pf::Buffer second = reservation.commit(page_size, page_size);
    CHECK(second.data == reservation.data() + page_size);
    CHECK(second.data[0] == std::byte{22});

    reservation.decommit(page_size, page_size);
    pf::Buffer recommitted = reservation.commit(page_size, page_size);
    CHECK(recommitted.data[0] == std::byte{0});
    CHECK(reservation.buffer().data[0] == std::byte{11});
  }

  SECTION("decommit whole reservation") {
    Reservation reservation(page_size * 2);
    pf::Buffer full = reservation.commit();
    full.data[0] = std::byte{33};
    full.data[page_size] = std::byte{44};

    reservation.decommit();
    pf::Buffer recommitted = reservation.commit();
    CHECK(recommitted.data[0] == std::byte{0});
    CHECK(recommitted.data[page_size] == std::byte{0});
  }

  SECTION("protect changes access permissions") {
    Reservation reservation(page_size);
    pf::Buffer buffer = reservation.commit();
    buffer.data[0] = std::byte{5};
    reservation.protect(ProtectionFlags(Protection::read));
    CHECK(reservation.buffer().data[0] == std::byte{5});
    reservation.protect(pf::Flag<Protection>(Protection::read_write));
    reservation.buffer().data[1] = std::byte{6};
    CHECK(reservation.buffer().data[1] == std::byte{6});
  }

  SECTION("explicit alignment") {
    const std::size_t alignment = page_size * 4;
    Reservation reservation(page_size, alignment);
    CHECK(reservation.alignment() == alignment);
    CHECK(reinterpret_cast<std::uintptr_t>(reservation.data()) % alignment == 0);
    pf::Buffer buffer = reservation.commit();
    buffer.data[0] = std::byte{77};
    CHECK(reservation.buffer().data[0] == std::byte{77});
    reservation.decommit();
    CHECK(reservation.commit().data[0] == std::byte{0});
  }

  SECTION("release is idempotent") {
    Reservation reservation(page_size);
    (void) reservation.commit();
    reservation.release();
    CHECK(reservation.is_null());
    CHECK(reservation.data() == nullptr);
    CHECK(reservation.page_size() == 0);
    reservation.release();
    CHECK(reservation.is_null());
    REQUIRE_PF_REQUIRE_FAIL(reservation.commit());
  }

  SECTION("move transfers ownership") {
    Reservation source(page_size);
    std::byte* const data = source.data();
    Reservation destination(std::move(source));
    CHECK(source.is_null());
    CHECK(source.size() == 0);
    CHECK(source.alignment() == 0);
    CHECK(source.page_size() == 0);
    CHECK(source.data() == nullptr);
    CHECK(destination.data() == data);
    CHECK(destination.size() == page_size);
    CHECK(destination.page_size() == page_size);

    Reservation assigned;
    assigned = std::move(destination);
    CHECK(destination.is_null());
    CHECK(destination.page_size() == 0);
    CHECK(assigned.data() == data);

    Reservation live(page_size);
    live = std::move(assigned);
    CHECK(assigned.is_null());
    CHECK(live.data() == data);
  }
}
