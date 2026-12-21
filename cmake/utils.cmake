function(m_target_cxx_modules
  TARGET_NAME 
  SCOPE 
  MODULE_FILE_SET_NAME
  MODULE_FILES
)

  target_sources(${TARGET_NAME}
    ${SCOPE}
      FILE_SET ${MODULE_FILE_SET_NAME} TYPE CXX_MODULES 
      FILES ${MODULE_FILES}
  )
endfunction()

function(target_cxx_modules_public TARGET_NAME)

  set(MODULE_FILES ${ARGN})
    
  m_target_cxx_modules(${TARGET_NAME} "PUBLIC" "public_cxx_modules" "${MODULE_FILES}")

endfunction()

function(target_cxx_modules_private TARGET_NAME)

  set(MODULE_FILES ${ARGN})

  m_target_cxx_modules(${TARGET_NAME} PRIVATE private_cxx_modules "${MODULE_FILES}")

endfunction()

set(PEDANTIC_COMPILE_OPTIONS
  -Wall
  -Wextra
  -Wpedantic
  -Werror
  -Wshadow
  -Wconversion
  -Wsign-conversion
  -Wcast-align
  -Wcast-qual
  -Wformat=2
  -Wundef
  -Wnull-dereference
  -Wdouble-promotion
  -Wimplicit-fallthrough
  -Wmissing-declarations
  -Wredundant-decls
  -Wstrict-overflow=5
  -Wswitch-enum
  -Wunreachable-code
)

# since CMake 4.5 the compiler shipped std / std.compat module sources are
# built as a synthesized target for every scanned C++20 or newer target,
# with the compile options of the first consuming target, even though
# nothing in this project imports std. libstdc++'s bits/std.cc evaluates
# undefined feature test macros under plain #if (e.g. __cpp_lib_senders),
# so -Wundef -Werror makes that compile fatal on bleeding edge libstdc++.
# -Wno-undef must come after the list to win the option ordering, and
# clang builds keep -Wundef as an error, so undefined macro regressions
# are still caught by the clang side of the validation matrix. Remove this
# once libstdc++ guards those macros.
# Also strict overflow std::chrono formatter is broken on gcc
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  list(REMOVE_ITEM PEDANTIC_COMPILE_OPTIONS -Wstrict-overflow=5)
  if (CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
    list(APPEND PEDANTIC_COMPILE_OPTIONS -Wno-undef)
  endif()
endif()

# Clang's lifetime analysis cannot yet distinguish a GSL pointer wrapper from
# the storage it points into, so its -Wdangling diagnostics stay warnings.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  list(APPEND PEDANTIC_COMPILE_OPTIONS -Wno-error=dangling)
endif()
