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

add_executable(linux_display_test display_test.cpp)
target_link_libraries(linux_display_test PRIVATE smooly_engine_linux)
add_test(NAME linux_display COMMAND linux_display_test)

add_executable(linux_access_test access_test.cpp)
target_link_libraries(linux_access_test PRIVATE smooly_engine_linux)
target_compile_definitions(linux_access_test PRIVATE SMOOLY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME linux_access COMMAND linux_access_test)

foreach(t linux_keys_test linux_core_test linux_loopback_test linux_access_test linux_display_test)
  target_compile_options(${t} PRIVATE -Wall -Wextra)
endforeach()

# The app's Linux cursor themes (renders the bundled SVGs into XCursor files). Needs Qt,
# which a build without the app may lack.
if(SMOOLY_BUILD_APP)
  find_package(Qt6 REQUIRED COMPONENTS Core Gui Svg)
else()
  find_package(Qt6 QUIET COMPONENTS Core Gui Svg)
endif()
if(Qt6_FOUND)
  add_executable(linux_cursors_test cursors_test.cpp ${PROJECT_SOURCE_DIR}/src/app/cursors_linux.cpp)
  target_include_directories(linux_cursors_test PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
  target_compile_definitions(linux_cursors_test PRIVATE SMOOLY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
  target_link_libraries(linux_cursors_test PRIVATE smooly_core Qt6::Core Qt6::Gui Qt6::Svg)
  add_test(NAME linux_cursors COMMAND linux_cursors_test)
  set_tests_properties(linux_cursors PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
endif()

add_executable(linux_shakecursor_test shakecursor_test.cpp)
target_link_libraries(linux_shakecursor_test PRIVATE smooly_engine_linux ${CMAKE_DL_LIBS})
target_compile_options(linux_shakecursor_test PRIVATE -Wall -Wextra)
add_test(NAME linux_shakecursor COMMAND linux_shakecursor_test)
