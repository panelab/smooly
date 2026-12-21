# Portable settings model, INI storage, scroll physics and shape recognition.
add_library(smooly_core STATIC ini.cpp store.cpp pixscale.cpp)
target_include_directories(smooly_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(smooly_core PUBLIC SMOOLY_VERSION="${PROJECT_VERSION}")
if(MSVC)
  target_compile_options(smooly_core PUBLIC /utf-8)
  target_compile_definitions(smooly_core PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
endif()
if(WIN32)
  target_link_libraries(smooly_core PRIVATE shell32 ole32)   # SHGetKnownFolderPath, CoTaskMemFree
endif()
