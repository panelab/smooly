# Linux engine tests. The loopback test needs /dev/uinput and readable /dev/input/event*;
# it reports "skipped" (exit 77) when they aren't available.
add_executable(linux_keys_test keys_test.cpp)
target_link_libraries(linux_keys_test PRIVATE smooly_engine_linux)
add_test(NAME linux_keys COMMAND linux_keys_test)

add_executable(linux_core_test core_test.cpp)
target_link_libraries(linux_core_test PRIVATE smooly_engine_linux)
add_test(NAME linux_core COMMAND linux_core_test)

add_executable(linux_loopback_test loopback_test.cpp)
target_link_libraries(linux_loopback_test PRIVATE smooly_engine_linux)
add_test(NAME linux_loopback COMMAND linux_loopback_test)
set_tests_properties(linux_loopback PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60 RUN_SERIAL TRUE)

foreach(t linux_keys_test linux_core_test linux_loopback_test)
  target_compile_options(${t} PRIVATE -Wall -Wextra)
endforeach()
