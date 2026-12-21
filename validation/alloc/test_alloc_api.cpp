#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.alloc;
import PixelForge.core;

PF_TEST_CASE("Alloc commit API surface", "[alloc][api]") {
  using pf::Flag;
  using pf::alloc::PageSize;
  using pf::alloc::Protection;
  using pf::alloc::ProtectionFlags;
  using pf::alloc::Reservation;

  constexpr ProtectionFlags read_write =
      ProtectionFlags(Protection::Read) | ProtectionFlags(Protection::Write);
  constexpr ProtectionFlags read_execute =
      ProtectionFlags(Protection::Read) | ProtectionFlags(Protection::Execute);
  const pf::alloc::SystemError system_error(42, "system failure");
  CHECK(system_error.error_code() == 42);
  CHECK(std::string_view(system_error.what()) == "system failure");

  STATIC_REQUIRE(std::is_default_constructible_v<Reservation>);
  STATIC_REQUIRE(std::is_constructible_v<Reservation, std::size_t>);
  STATIC_REQUIRE(std::is_constructible_v<Reservation, std::size_t, std::size_t>);
  STATIC_REQUIRE(
      std::is_constructible_v<Reservation, std::size_t, std::size_t, PageSize>);
  STATIC_REQUIRE(
      !std::is_constructible_v<Reservation, std::size_t, std::size_t, std::size_t>);
  STATIC_REQUIRE(!std::is_copy_constructible_v<Reservation>);
  STATIC_REQUIRE(!std::is_copy_assignable_v<Reservation>);
  STATIC_REQUIRE(std::is_move_constructible_v<Reservation>);
  STATIC_REQUIRE(std::is_move_assignable_v<Reservation>);
  STATIC_REQUIRE(
      std::is_same_v<decltype(std::declval<Reservation&>().commit()), pf::Buffer>);
  STATIC_REQUIRE(std::is_same_v<decltype(std::declval<Reservation&>().commit(
                                    ProtectionFlags(Protection::Read))),
                                pf::Buffer>);
  STATIC_REQUIRE(std::is_same_v<decltype(std::declval<Reservation&>().commit(read_write)),
                                pf::Buffer>);
  STATIC_REQUIRE(std::is_same_v<
                 decltype(std::declval<Reservation&>().commit(
                     std::size_t{}, std::size_t{}, ProtectionFlags(Protection::Read))),
                 pf::Buffer>);
  STATIC_REQUIRE(
      std::is_same_v<decltype(std::declval<Reservation&>().commit_lazy()), pf::Buffer>);
  STATIC_REQUIRE(
      std::is_same_v<
          decltype(std::declval<Reservation&>().commit_lazy(
              std::size_t{}, std::size_t{}, ProtectionFlags(Protection::ReadExecute))),
          pf::Buffer>);
  STATIC_REQUIRE(
      std::is_same_v<decltype(std::declval<Reservation&>().buffer()), pf::Buffer>);
  STATIC_REQUIRE(std::is_same_v<decltype(std::declval<const Reservation&>().buffer()),
                                pf::BufferView>);
  STATIC_REQUIRE(
      std::is_same_v<decltype(std::declval<Reservation&>().data()), std::byte*>);
  STATIC_REQUIRE(std::is_same_v<decltype(std::declval<const Reservation&>().data()),
                                const std::byte*>);
  STATIC_REQUIRE(std::is_same_v<decltype(pf::alloc::native_page_size()), std::size_t>);
  STATIC_REQUIRE(std::is_same_v<decltype(pf::alloc::large_page_size()), std::size_t>);
  STATIC_REQUIRE(std::is_same_v<decltype(std::declval<const Reservation&>().page_size()),
                                std::size_t>);

  STATIC_REQUIRE(read_write == Protection::ReadWrite);
  STATIC_REQUIRE(read_execute.val() ==
                 static_cast<std::uint8_t>(Protection::ReadExecute));
  STATIC_REQUIRE((ProtectionFlags(Protection::ReadWriteExecute) &
                  ProtectionFlags(Protection::Execute)) ==
                 ProtectionFlags(Protection::Execute));
  STATIC_REQUIRE(Flag<Protection>(Protection::None).val() == std::uint8_t{0});
  STATIC_REQUIRE(std::is_base_of_v<pf::Exception, pf::alloc::SystemError>);
}
