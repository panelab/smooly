# macOS input engine: CGEventTap + CGEventPost, NSWorkspace app rules, IOHIDManager mice.
add_library(smooly_engine_mac STATIC engine_mac.mm keycheck.cpp)
target_include_directories(smooly_engine_mac PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(smooly_engine_mac PUBLIC
  smooly_core
  "-framework ApplicationServices"
  "-framework CoreFoundation"
  "-framework AppKit"
  "-framework IOKit"
  "-framework Carbon"
  "-framework QuartzCore"
  "-framework CoreVideo")
# engine_mac.mm keeps NSWorkspace observers and dispatch objects in C++ members: ARC owns them.
target_compile_options(smooly_engine_mac PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
