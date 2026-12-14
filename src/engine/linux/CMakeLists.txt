# The Linux engine: evdev grab + uinput virtual devices. No Qt, no libevdev; libxcb is
# loaded at run time only when an X display is present.
find_package(Threads REQUIRED)
add_library(smooly_engine_linux STATIC
  engine_linux.cpp access.cpp core.cpp devices.cpp uinput.cpp actions.cpp keys.cpp hypr.cpp x11focus.cpp migrate.cpp shakecursor.cpp rt.cpp)
target_include_directories(smooly_engine_linux PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(smooly_engine_linux PUBLIC smooly_core PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_compile_options(smooly_engine_linux PRIVATE -Wall -Wextra)
