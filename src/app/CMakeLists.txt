find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Qml Quick QuickControls2 Svg Network)
qt_standard_project_setup()

qt_add_executable(smooly
  main.cpp
  backend.cpp backend.h
  models.cpp
  keys.cpp keys.h
  iconprovider.cpp iconprovider.h
  i18n.cpp i18n.h
)

set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(smooly
  URI Smooly
  VERSION 1.0
  NO_RESOURCE_TARGET_PATH
  RESOURCE_PREFIX /qt/qml/Smooly
  QML_FILES
    qml/Main.qml
    qml/Theme.qml
    qml/controls/Btn.qml
    qml/controls/ButtonOptions.qml
    qml/controls/Caption.qml
    qml/controls/Check.qml
    qml/controls/Choice.qml
    qml/controls/ChoiceMenu.qml
    qml/controls/Confirm.qml
    qml/controls/Divider.qml
    qml/controls/IconButton.qml
    qml/controls/KeyField.qml
    qml/controls/Label2.qml
    qml/controls/LinkItem.qml
    qml/controls/ModifierKeys.qml
    qml/controls/Page.qml
    qml/controls/PopButton.qml
    qml/controls/ScrollPreview.qml
    qml/controls/SectionTitle.qml
    qml/controls/SliderRow.qml
    qml/controls/Switch2.qml
    qml/controls/TextPrompt.qml
    qml/controls/Toast.qml
    qml/pages/AboutPage.qml
    qml/pages/AppsPage.qml
    qml/pages/ButtonsPage.qml
    qml/pages/GeneralPage.qml
    qml/pages/PointerPage.qml
    qml/pages/ScrollingPage.qml
  RESOURCES
    icons/apps.svg icons/bug.svg icons/check.svg icons/chevrons.svg icons/gear.svg icons/github.svg icons/globe.svg
    icons/heart.svg icons/info.svg icons/mail.svg icons/more.svg icons/mouse.svg icons/plus.svg
    icons/pointer.svg icons/refresh.svg icons/scroll.svg icons/smooly.svg icons/tray.svg
    icons/warn.svg icons/infoi.svg
)

# Linux desktops have no one UI font (and many fall back to DejaVu Sans), so smooly ships
# Inter there. Windows uses Segoe UI and macOS the system font; they don't carry the 830 KB.
if(UNIX AND NOT APPLE)
  qt_add_resources(smooly fonts PREFIX /fonts BASE fonts
    FILES fonts/Inter-Regular.ttf fonts/Inter-SemiBold.ttf)
endif()

# Interface translations (i18n.h): one JSON map per language. strings.json is the
# English list they are checked against, not a translation.
file(GLOB _smooly_i18n RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/i18n CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.json)
list(REMOVE_ITEM _smooly_i18n strings.json)
if(_smooly_i18n)
  list(TRANSFORM _smooly_i18n PREPEND i18n/)
  qt_add_resources(smooly i18n PREFIX /i18n BASE i18n FILES ${_smooly_i18n})
endif()

# Windows and the Linux AppImage download raster packs on first use. Linux
# distro packages can keep them offline. Only Windows needs to draw .cur files.
if(WIN32)
  set(_cursor_cache_default ON)
else()
  set(_cursor_cache_default OFF)
endif()
option(SMOOLY_CURSOR_CACHE "Draw and download cursor themes on first use (Windows or Linux)" ${_cursor_cache_default})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND SMOOLY_CURSOR_CACHE)
  target_compile_definitions(smooly PRIVATE SMOOLY_DOWNLOAD_PACKS)
endif()
if(SMOOLY_CURSOR_CACHE)
  target_sources(smooly PRIVATE cursorbuild.cpp cursorbuild.h cursorcache.cpp cursorcache.h)
  target_compile_definitions(smooly PRIVATE SMOOLY_CURSOR_CACHE)
  target_link_libraries(smooly PRIVATE Qt6::Network)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  include(GNUInstallDirs)
  target_sources(smooly PRIVATE cursors_linux.cpp cursors_linux.h)
  target_compile_definitions(smooly PRIVATE
    SMOOLY_DATADIR="${CMAKE_INSTALL_FULL_DATADIR}"
    SMOOLY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
endif()

target_link_libraries(smooly PRIVATE
  ${SMOOLY_ENGINE} smooly_core
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)

# ---- In-app updates (see updater.h) ----------------------------------------------------
# Every platform reads a signed appcast from the latest release. The public half of the
# EdDSA key is built in; the private half is the release workflow's SPARKLE_ED_PRIVATE_KEY
# secret. Cache entries so a test build can use its own feed and key.
option(SMOOLY_UPDATER "Build in the in-app updater (Sparkle / WinSparkle / AppImage)" ON)
set(SMOOLY_UPDATE_KEY "pKvayPnpOjVsZ1mBt344cCP/VFX12i5uVffi+lIKW6I=" CACHE STRING "EdDSA public key updates are signed with")
set(SMOOLY_SPARKLE_FEED "https://github.com/panelab/smooly/releases/latest/download/appcast.xml" CACHE STRING "macOS: Sparkle appcast URL")
set(SMOOLY_SPARKLE_KEY "${SMOOLY_UPDATE_KEY}")
if(SMOOLY_UPDATER)
  target_compile_definitions(smooly PRIVATE SMOOLY_HAVE_UPDATER=1 SMOOLY_UPDATE_KEY="${SMOOLY_UPDATE_KEY}")
  if(APPLE)
    # Sparkle, downloaded once at configure time (pinned by hash), linked and embedded.
    set(SPARKLE_VERSION 2.10.1)
    set(SPARKLE_DIR ${CMAKE_BINARY_DIR}/_deps/sparkle-${SPARKLE_VERSION})
    if(NOT EXISTS ${SPARKLE_DIR}/Sparkle.framework)
      file(DOWNLOAD https://github.com/sparkle-project/Sparkle/releases/download/${SPARKLE_VERSION}/Sparkle-${SPARKLE_VERSION}.tar.xz
           ${CMAKE_BINARY_DIR}/_deps/Sparkle-${SPARKLE_VERSION}.tar.xz
           EXPECTED_HASH SHA256=1a856d2a9edb8e628de88121d7be04cf0e2167f8641650b78fca00b14244cf27 TLS_VERIFY ON)
      file(MAKE_DIRECTORY ${SPARKLE_DIR})
      execute_process(COMMAND tar -xJf ${CMAKE_BINARY_DIR}/_deps/Sparkle-${SPARKLE_VERSION}.tar.xz -C ${SPARKLE_DIR} Sparkle.framework
                      RESULT_VARIABLE sparkle_rc)
      if(NOT sparkle_rc EQUAL 0)
        message(FATAL_ERROR "Could not unpack Sparkle")
      endif()
    endif()
    target_sources(smooly PRIVATE updater_mac.mm)
    set_source_files_properties(updater_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_compile_options(smooly PRIVATE -F${SPARKLE_DIR})
    target_link_options(smooly PRIVATE -F${SPARKLE_DIR} -framework Sparkle -Wl,-rpath,@executable_path/../Frameworks)
    add_custom_command(TARGET smooly POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:smooly>/Frameworks"
      COMMAND rm -rf "$<TARGET_BUNDLE_CONTENT_DIR:smooly>/Frameworks/Sparkle.framework"
      COMMAND ditto "${SPARKLE_DIR}/Sparkle.framework" "$<TARGET_BUNDLE_CONTENT_DIR:smooly>/Frameworks/Sparkle.framework"
      COMMENT "Embedding Sparkle.framework"
      VERBATIM)
  elseif(WIN32)
    # WinSparkle, downloaded once at configure time (pinned by hash); its DLL ships next to smooly.exe.
    set(WINSPARKLE_VERSION 0.9.4)
    set(WINSPARKLE_DIR ${CMAKE_BINARY_DIR}/_deps/WinSparkle-${WINSPARKLE_VERSION})
    if(NOT EXISTS ${WINSPARKLE_DIR}/include/winsparkle.h)
      file(DOWNLOAD https://github.com/vslavik/winsparkle/releases/download/v${WINSPARKLE_VERSION}/WinSparkle-${WINSPARKLE_VERSION}.zip
           ${CMAKE_BINARY_DIR}/_deps/WinSparkle-${WINSPARKLE_VERSION}.zip
           EXPECTED_HASH SHA256=6037df37fc263bd1650a1c4949681a9d40ffe991d01f35892a406cb5d103c976 TLS_VERIFY ON)
      file(ARCHIVE_EXTRACT INPUT ${CMAKE_BINARY_DIR}/_deps/WinSparkle-${WINSPARKLE_VERSION}.zip DESTINATION ${CMAKE_BINARY_DIR}/_deps)
    endif()
    target_sources(smooly PRIVATE updater_win.cpp)
    target_include_directories(smooly PRIVATE ${WINSPARKLE_DIR}/include)
    target_link_libraries(smooly PRIVATE ${WINSPARKLE_DIR}/x64/Release/WinSparkle.lib)
    add_custom_command(TARGET smooly POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WINSPARKLE_DIR}/x64/Release/WinSparkle.dll" "$<TARGET_FILE_DIR:smooly>"
      VERBATIM)
  else()
    target_sources(smooly PRIVATE updater_linux.cpp sigcheck.cpp
      ${PROJECT_SOURCE_DIR}/third_party/tweetnacl/tweetnacl.c)
    target_include_directories(smooly PRIVATE ${PROJECT_SOURCE_DIR}/third_party/tweetnacl)
    target_link_libraries(smooly PRIVATE Qt6::Network)
  endif()
endif()

if(WIN32)
  set_target_properties(smooly PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_libraries(smooly PRIVATE dwmapi psapi)
  target_sources(smooly PRIVATE ${PROJECT_SOURCE_DIR}/packaging/windows/smooly.rc)
elseif(APPLE)
  set(SMOOLY_ICNS ${PROJECT_SOURCE_DIR}/packaging/macos/smooly.icns)
  set_source_files_properties(${SMOOLY_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(smooly PRIVATE ${SMOOLY_ICNS})
  set_target_properties(smooly PROPERTIES
    MACOSX_BUNDLE_ICON_FILE smooly.icns
    MACOSX_BUNDLE TRUE
    OUTPUT_NAME smooly
    MACOSX_BUNDLE_INFO_PLIST ${PROJECT_SOURCE_DIR}/src/engine/mac/Info.plist.in
    MACOSX_BUNDLE_GUI_IDENTIFIER com.smooly.app
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
  # macOS ties the Accessibility permission to the code signature. The linker's ad-hoc
  # signature changes with every build, so each rebuild looks like a new app and the
  # old "allowed" switch no longer applies. Signing with a real identity (an "Apple
  # Development" certificate is enough; see `security find-identity -v -p codesigning`)
  # keeps the permission across rebuilds.
  set(SMOOLY_CODESIGN_IDENTITY "" CACHE STRING "macOS: identity to sign smooly.app with after each build (empty = ad-hoc)")
  if(SMOOLY_CODESIGN_IDENTITY)
    add_custom_command(TARGET smooly POST_BUILD
      COMMAND codesign --force --deep --sign "${SMOOLY_CODESIGN_IDENTITY}" "$<TARGET_BUNDLE_DIR:smooly>"
      COMMENT "Signing smooly.app as ${SMOOLY_CODESIGN_IDENTITY}"
      VERBATIM)
  endif()
endif()

include(GNUInstallDirs)
install(TARGETS smooly
  BUNDLE DESTINATION .
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # smooly's cursor themes: only the SVG masters ship; the app renders them into an
  # XCursor theme on first use (cursors_linux.h).
  file(GLOB _cursor_indexes ${PROJECT_SOURCE_DIR}/cursors/*/svg/index.ini)
  foreach(_idx ${_cursor_indexes})
    get_filename_component(_svgdir ${_idx} DIRECTORY)
    get_filename_component(_theme ${_svgdir} DIRECTORY)
    get_filename_component(_theme ${_theme} NAME)
    install(DIRECTORY ${_svgdir} DESTINATION ${CMAKE_INSTALL_DATADIR}/smooly/cursors/${_theme})
  endforeach()
  if(SMOOLY_CURSOR_CACHE)
    install(FILES ${PROJECT_SOURCE_DIR}/cursors/packs.ini ${PROJECT_SOURCE_DIR}/cursors/ATTRIBUTION.txt
            DESTINATION ${CMAKE_INSTALL_DATADIR}/smooly/cursors)
  else()
    # The bundled raster packs (macOS Light / Dark, Linux (Sharp), Amber: Bibata, GPL-3.0)
    # ship their Regular folder; the app converts it into an XCursor theme the same way as a
    # pack the user adds. Generated vector themes (an svg/ next to Regular/) are skipped.
    file(GLOB _pack_infs ${PROJECT_SOURCE_DIR}/cursors/*/Regular/install.inf)
    foreach(_inf ${_pack_infs})
      get_filename_component(_regdir ${_inf} DIRECTORY)
      get_filename_component(_themedir ${_regdir} DIRECTORY)
      get_filename_component(_theme ${_themedir} NAME)
      if(NOT EXISTS ${_themedir}/svg/index.ini)
        install(DIRECTORY ${_regdir} DESTINATION ${CMAKE_INSTALL_DATADIR}/smooly/cursors/${_theme}
                FILES_MATCHING PATTERN "*.cur" PATTERN "*.ani" PATTERN "*.inf")
      endif()
    endforeach()
  endif()
  install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/com.smooly.Smooly.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/icons/smooly.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps RENAME com.smooly.Smooly.svg)
  # What a package needs for smooly to reach the mouse without root: /dev/uinput for the
  # `input` group, the uinput module at boot, and a user service to start it with the session.
  option(SMOOLY_INSTALL_SYSTEM_FILES "Linux: install the udev rule, modules-load entry and systemd user unit" ON)
  if(SMOOLY_INSTALL_SYSTEM_FILES)
    configure_file(${PROJECT_SOURCE_DIR}/packaging/linux/smooly.service.in ${CMAKE_CURRENT_BINARY_DIR}/smooly.service @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/smooly.service DESTINATION lib/systemd/user)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/99-smooly-uinput.rules DESTINATION lib/udev/rules.d)
    # Mice (not keyboards) readable by the person at the computer: works without the input group.
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/70-smooly-mice.rules DESTINATION lib/udev/rules.d)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/smooly-uinput.conf DESTINATION lib/modules-load.d RENAME smooly.conf)
  endif()
endif()
