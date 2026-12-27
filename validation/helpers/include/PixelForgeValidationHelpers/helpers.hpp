#ifndef PIXELFORGE_VALIDATION_HELPERS_HELPERS_HPP
#define PIXELFORGE_VALIDATION_HELPERS_HELPERS_HPP

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
#define REQUIRE_PF_REQUIRE_FAIL(val) REQUIRE_THROWS_AS(val, RequireFail)
#else
#define REQUIRE_PF_REQUIRE_FAIL(val) \
  do {                               \
    if constexpr (false) {           \
      (void) (val);                  \
    }                                \
  } while (0)
#endif

#define PF_TEST_CASE(test_name, tags) TEST_CASE(tags ": " test_name, tags)

#endif /* PIXELFORGE_VALIDATION_HELPERS_HELPERS_HPP */
