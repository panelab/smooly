# Pure logic of the macOS engine (no Apple headers): key translation, wheel-to-pixel
# emission and the gesture scroll phases. Builds anywhere:
#   g++ -std=c++17 -I src/core -I src/engine/mac tests/mac/mac_logic_test.cpp -o mac_logic_test
add_executable(mac_logic_test mac_logic_test.cpp)
target_include_directories(mac_logic_test PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../../src/core
  ${CMAKE_CURRENT_SOURCE_DIR}/../../src/engine/mac)
add_test(NAME mac_logic COMMAND mac_logic_test)
