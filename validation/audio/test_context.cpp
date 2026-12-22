#include <type_traits>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

static_assert(!std::is_copy_constructible_v<pf::audio::Context>);
static_assert(!std::is_move_constructible_v<pf::audio::Context>);
static_assert(
    std::is_same_v<decltype(std::declval<pf::audio::Context&>().native_handle()),
                   ma_context*>);
static_assert(
    std::is_same_v<decltype(std::declval<const pf::audio::Context&>().native_handle()),
                   const ma_context*>);

PF_TEST_CASE("context initializes and uninitializes with default backends", "[audio]") {
  pf::audio::Context context;
  CHECK(context.native_handle() != nullptr);
}

PF_TEST_CASE("context initializes and uninitializes with the null backend", "[audio]") {
  pf::audio::Context context({.backends = {}, .null_backend = true});
  CHECK(context.native_handle()->backend ==
        pf::audio::to_native(pf::audio::Backend::Null));
}

PF_TEST_CASE("context honours an explicit backend list", "[audio]") {
  const pf::audio::Backend backends[] = {pf::audio::Backend::Null};
  const pf::audio::Context context({.backends = backends, .null_backend = false});
  CHECK(context.native_handle()->backend ==
        pf::audio::to_native(pf::audio::Backend::Null));
}
