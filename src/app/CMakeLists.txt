find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Qml Quick QuickControls2 Svg Network)
qt_standard_project_setup()

qt_add_executable(smooly
  main.cpp
  backend.cpp backend.h
  models.cpp
  keys.cpp keys.h
  iconprovider.cpp iconprovider.h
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
    qml/controls/Page.qml
    qml/controls/PopButton.qml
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

target_link_libraries(smooly PRIVATE
  ${SMOOLY_ENGINE} smooly_core
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)

if(WIN32)
  set_target_properties(smooly PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_libraries(smooly PRIVATE dwmapi)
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
  # Sparkle: in-app updates. The framework is downloaded once at configure time (pinned by
  # hash), linked, and copied into the bundle. Releases publish a signed appcast.xml next to
  # the disk image; the app reads it from the latest release.
  option(SMOOLY_SPARKLE "macOS: build in Sparkle for in-app updates" ON)
  if(SMOOLY_SPARKLE)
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
    target_compile_definitions(smooly PRIVATE SMOOLY_HAVE_SPARKLE=1)
    target_compile_options(smooly PRIVATE -F${SPARKLE_DIR})
    target_link_options(smooly PRIVATE -F${SPARKLE_DIR} -framework Sparkle -Wl,-rpath,@executable_path/../Frameworks)
    add_custom_command(TARGET smooly POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:smooly>/Frameworks"
      COMMAND rm -rf "$<TARGET_BUNDLE_CONTENT_DIR:smooly>/Frameworks/Sparkle.framework"
      COMMAND ditto "${SPARKLE_DIR}/Sparkle.framework" "$<TARGET_BUNDLE_CONTENT_DIR:smooly>/Frameworks/Sparkle.framework"
      COMMENT "Embedding Sparkle.framework"
      VERBATIM)
  endif()
  # Where updates come from and the public half of the key they are signed with (the private
  # half is the SPARKLE_ED_PRIVATE_KEY secret of the release workflow). Cache entries so a
  # test build can point at its own feed and key.
  set(SMOOLY_SPARKLE_FEED "https://github.com/panelab/smooly/releases/latest/download/appcast.xml" CACHE STRING "macOS: Sparkle appcast URL")
  set(SMOOLY_SPARKLE_KEY "pKvayPnpOjVsZ1mBt344cCP/VFX12i5uVffi+lIKW6I=" CACHE STRING "macOS: Sparkle EdDSA public key")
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
  install(FILES ${PROJECT_SOURCE_DIR}/packaging/linux/com.smooly.Smooly.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/icons/smooly.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps RENAME com.smooly.Smooly.svg)
endif()
