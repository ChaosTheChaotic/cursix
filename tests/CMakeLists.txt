# Hardware free tests, the core is a pure function over a caller built device
add_executable(smoke smoke.c)
target_link_libraries(smoke PRIVATE cursix_core Threads::Threads ${CMAKE_DL_LIBS})
add_test(NAME smoke COMMAND smoke)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(CMOCKA QUIET IMPORTED_TARGET cmocka)
endif()

if(TARGET PkgConfig::CMOCKA)
  foreach(t test_config test_speed test_touchpad test_misc)
    add_executable(${t} ${t}.c)
    target_link_libraries(${t} PRIVATE cursix_core PkgConfig::CMOCKA
                                     Threads::Threads ${CMAKE_DL_LIBS})
    target_compile_definitions(${t} PRIVATE _GNU_SOURCE)
    add_test(NAME ${t} COMMAND ${t})
    set_tests_properties(${t} PROPERTIES ENVIRONMENT "CMOCKA_MESSAGE_OUTPUT=TAP")
  endforeach()
else()
  message(STATUS "cmocka not found: only the smoke test will run")
endif()
