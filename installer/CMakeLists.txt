find_package(nlohmann_json CONFIG REQUIRED)

add_library(pyappexec_installer_core STATIC
    src/ProjectInspector.cpp
    src/IniTemplate.cpp
    src/BinaryPackager.cpp
    src/SettingsModel.cpp
)
target_include_directories(pyappexec_installer_core PUBLIC
    ${CMAKE_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(pyappexec_installer_core PUBLIC pyappexec_config PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(pyappexec_installer_core PROPERTIES AUTOMOC OFF AUTORCC OFF)

if(WIN32)
    target_sources(pyappexec_installer_core PRIVATE src/RuntimeDependencies.cpp)
    set(_installer_icon_rc "${CMAKE_BINARY_DIR}/appicon.rc")
    configure_file(${CMAKE_SOURCE_DIR}/resources/win/appicon.rc.in "${_installer_icon_rc}" @ONLY)
    set(INSTALLER_SOURCES src/win32/InstallerWindow.cpp "${_installer_icon_rc}")
else()
    set(INSTALLER_SOURCES
        src/InstallerApp.cpp
        src/InstallerWindow.cpp
        src/UiWidgets.cpp
        src/main_installer.cpp
        ${CMAKE_SOURCE_DIR}/installer/include/installer/InstallerWindow.hpp
        ${CMAKE_SOURCE_DIR}/resources/qt_resources.qrc
    )
    if(APPLE)
        target_link_libraries(pyappexec_installer_core PUBLIC Qt6::Gui)
    endif()
endif()

add_executable(pyappexec_installer ${INSTALLER_SOURCES})
set_common_runtime_output(pyappexec_installer)
target_link_libraries(pyappexec_installer PRIVATE pyappexec_installer_core)

if(WIN32)
    configure_native_gui(pyappexec_installer)
else()
    target_link_libraries(pyappexec_installer PRIVATE Qt6::Widgets)
endif()

if(BUILD_TESTING)
    add_executable(pyappexec_installer_test_driver ${CMAKE_SOURCE_DIR}/tests/installer_driver.cpp)
    target_link_libraries(pyappexec_installer_test_driver PRIVATE pyappexec_installer_core)
    if(APPLE)
        target_sources(pyappexec_installer_test_driver PRIVATE ${CMAKE_SOURCE_DIR}/resources/qt_resources.qrc)
    else()
        set_target_properties(pyappexec_installer_test_driver PROPERTIES AUTOMOC OFF AUTORCC OFF)
    endif()
    if(MINGW)
        target_link_options(pyappexec_installer_test_driver PRIVATE -municode)
    endif()
    set_common_runtime_output(pyappexec_installer_test_driver)
endif()
