# smooly's Windows engine: low-level hooks, SendInput, cursor themes, HID++, updater.
# Qt-free; the app links it through smooly::createEngine() (src/core/engine.h).
add_library(smooly_engine_win STATIC engine_win.cpp)
target_include_directories(smooly_engine_win PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(smooly_engine_win
  PUBLIC smooly_core
  PRIVATE user32 gdi32 gdiplus comctl32 shell32 advapi32 winmm dwmapi uxtheme comdlg32
          wininet ole32 oleaut32 setupapi hid)
target_compile_definitions(smooly_engine_win PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
if(MSVC)
  target_compile_options(smooly_engine_win PRIVATE /W3)
else()
  target_compile_options(smooly_engine_win PRIVATE -Wall)
endif()
