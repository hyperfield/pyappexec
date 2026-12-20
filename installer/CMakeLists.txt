add_library(pyappexec_installer_core STATIC
    src/ProjectInspector.cpp
    src/IniTemplate.cpp
    src/BinaryPackager.cpp
    src/SettingsModel.cpp
)
target_include_directories(pyappexec_installer_core PUBLIC
    ${CMAKE_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(pyappexec_installer_core PUBLIC Qt6::Widgets pyappexec_config)
set_target_properties(pyappexec_installer_core PROPERTIES AUTOMOC OFF AUTORCC OFF)

set(INSTALLER_SOURCES
    src/InstallerApp.cpp
    src/InstallerWindow.cpp
    src/UiWidgets.cpp
    src/main_installer.cpp
    ${CMAKE_SOURCE_DIR}/installer/include/installer/InstallerWindow.hpp
    ${CMAKE_SOURCE_DIR}/resources/qt_resources.qrc
)

# Ensure the Windows icon resource is embedded, mirroring the launcher binary.
if(WIN32)
    set(_installer_icon_rc "${CMAKE_BINARY_DIR}/appicon.rc")
    configure_file(${CMAKE_SOURCE_DIR}/resources/win/appicon.rc.in "${_installer_icon_rc}" @ONLY)
    list(APPEND INSTALLER_SOURCES "${_installer_icon_rc}")
endif()

add_executable(pyappexec_installer ${INSTALLER_SOURCES})
set_common_runtime_output(pyappexec_installer)

# Hide the console window on Windows builds for the GUI binary.
if(WIN32)
    set_target_properties(pyappexec_installer PROPERTIES WIN32_EXECUTABLE TRUE)
    copy_windows_platform_plugin(pyappexec_installer)
endif()

target_include_directories(pyappexec_installer
    PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/installer/include
)

target_link_libraries(pyappexec_installer
    PRIVATE
        pyappexec_installer_core
)

if(BUILD_TESTING AND BUILD_LAUNCHER AND BUILD_GUI_LAUNCHER)
    add_executable(pyappexec_installer_test_driver
        ${CMAKE_SOURCE_DIR}/tests/installer_driver.cpp
        ${CMAKE_SOURCE_DIR}/resources/qt_resources.qrc)
    target_link_libraries(pyappexec_installer_test_driver PRIVATE pyappexec_installer_core)
    set_common_runtime_output(pyappexec_installer_test_driver)
endif()
