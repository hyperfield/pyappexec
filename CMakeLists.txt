if(NOT DEFINED CMAKE_POLICY_DEFAULT_CMP0167)
    set(CMAKE_POLICY_DEFAULT_CMP0167 OLD)
endif()

cmake_minimum_required(VERSION 3.16)

set(_PYAPPEXEC_VERSION_HEADER "${CMAKE_CURRENT_LIST_DIR}/include/app_version.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_PYAPPEXEC_VERSION_HEADER}")
file(READ "${_PYAPPEXEC_VERSION_HEADER}" _PYAPPEXEC_VERSION_HEADER_CONTENTS)
string(REGEX MATCH "kAppVersion[^\"\\n]*\"([^\"]+)\"" _PYAPPEXEC_VERSION_MATCH "${_PYAPPEXEC_VERSION_HEADER_CONTENTS}")
if(NOT _PYAPPEXEC_VERSION_MATCH)
    message(FATAL_ERROR "Unable to extract kAppVersion from ${_PYAPPEXEC_VERSION_HEADER}")
endif()
set(PYAPPEXEC_APP_VERSION "${CMAKE_MATCH_1}")
string(REPLACE "." ";" _PYAPPEXEC_VER_LIST "${PYAPPEXEC_APP_VERSION}")
list(GET _PYAPPEXEC_VER_LIST 0 PYAPPEXEC_VERSION_MAJOR)
list(LENGTH _PYAPPEXEC_VER_LIST _PYAPPEXEC_VER_LEN)
if(_PYAPPEXEC_VER_LEN GREATER 1)
    list(GET _PYAPPEXEC_VER_LIST 1 PYAPPEXEC_VERSION_MINOR)
else()
    set(PYAPPEXEC_VERSION_MINOR 0)
endif()
if(_PYAPPEXEC_VER_LEN GREATER 2)
    list(GET _PYAPPEXEC_VER_LIST 2 PYAPPEXEC_VERSION_PATCH)
else()
    set(PYAPPEXEC_VERSION_PATCH 0)
endif()
set(PYAPPEXEC_FILE_VERSION "${PYAPPEXEC_VERSION_MAJOR},${PYAPPEXEC_VERSION_MINOR},${PYAPPEXEC_VERSION_PATCH},0")
set(PYAPPEXEC_VERSION_STRING "${PYAPPEXEC_APP_VERSION}")

project(pyappexec VERSION ${PYAPPEXEC_APP_VERSION} LANGUAGES C CXX)
option(BUILD_TESTING "Build and register PyAppExec regression tests" OFF)
include(CTest)

option(BUILD_LAUNCHER "Build the PyAppExec launcher" ON)
option(BUILD_GUI_LAUNCHER "Build the graphical launcher alongside the CLI" ON)
option(BUILD_INSTALLER "Build the PyAppExec installer" ON)

if(POLICY CMP0167)
    cmake_policy(SET CMP0167 OLD)
endif()

# vcpkg discovery convenience for developers using a toolchain or VCPKG_ROOT
set(_PYAPPEXEC_VCPKG_ROOT "")
if(DEFINED CMAKE_TOOLCHAIN_FILE)
    get_filename_component(_pyappexec_toolchain_dir "${CMAKE_TOOLCHAIN_FILE}" DIRECTORY)
    get_filename_component(_pyappexec_scripts_dir "${_pyappexec_toolchain_dir}" DIRECTORY)
    get_filename_component(_pyappexec_candidate_root "${_pyappexec_scripts_dir}" DIRECTORY)
    if(EXISTS "${_pyappexec_candidate_root}/installed")
        set(_PYAPPEXEC_VCPKG_ROOT "${_pyappexec_candidate_root}")
    endif()
endif()
if(NOT _PYAPPEXEC_VCPKG_ROOT AND DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}")
    set(_PYAPPEXEC_VCPKG_ROOT "$ENV{VCPKG_ROOT}")
elseif(NOT _PYAPPEXEC_VCPKG_ROOT AND DEFINED VCPKG_ROOT AND EXISTS "${VCPKG_ROOT}")
    set(_PYAPPEXEC_VCPKG_ROOT "${VCPKG_ROOT}")
endif()
if(_PYAPPEXEC_VCPKG_ROOT)
    file(TO_CMAKE_PATH "${_PYAPPEXEC_VCPKG_ROOT}" _PYAPPEXEC_VCPKG_ROOT)
    if(NOT DEFINED ENV{VCPKG_ROOT})
        set(ENV{VCPKG_ROOT} "${_PYAPPEXEC_VCPKG_ROOT}")
    endif()
endif()

if(DEFINED VCPKG_TARGET_TRIPLET)
    set(_PYAPPEXEC_VCPKG_TRIPLET "${VCPKG_TARGET_TRIPLET}")
elseif(WIN32)
    set(_PYAPPEXEC_VCPKG_TRIPLET "x64-windows")
endif()

if(_PYAPPEXEC_VCPKG_ROOT AND _PYAPPEXEC_VCPKG_TRIPLET)
    if(DEFINED VCPKG_INSTALLED_DIR)
        set(_PYAPPEXEC_INSTALLED_DIR "${VCPKG_INSTALLED_DIR}")
    else()
        set(_PYAPPEXEC_INSTALLED_DIR "${_PYAPPEXEC_VCPKG_ROOT}/installed")
    endif()
    set(_PYAPPEXEC_VCPKG_PREFIX "${_PYAPPEXEC_INSTALLED_DIR}/${_PYAPPEXEC_VCPKG_TRIPLET}")
    list(APPEND CMAKE_PREFIX_PATH "${_PYAPPEXEC_VCPKG_PREFIX}" "${_PYAPPEXEC_VCPKG_PREFIX}/share")
    list(APPEND CMAKE_PROGRAM_PATH
        "${_PYAPPEXEC_VCPKG_PREFIX}/tools"
        "${_PYAPPEXEC_VCPKG_PREFIX}/tools/pkgconf"
        "${_PYAPPEXEC_VCPKG_PREFIX}/tools/glib"
    )
    list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)
    list(REMOVE_DUPLICATES CMAKE_PROGRAM_PATH)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export compile_commands.json for tooling" FORCE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)
if(NOT WIN32 AND ((BUILD_LAUNCHER AND BUILD_GUI_LAUNCHER) OR BUILD_INSTALLER))
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
endif()

if(WIN32)
    add_compile_definitions(_WIN32_WINNT=0x0601 NOMINMAX)
endif()

add_compile_definitions(BOOST_PROCESS_VERSION=1)

function(set_common_runtime_output target_name)
    if(NOT TARGET ${target_name})
        return()
    endif()
    if(CMAKE_CONFIGURATION_TYPES)
        foreach(config ${CMAKE_CONFIGURATION_TYPES})
            string(TOUPPER "${config}" CONFIG_UPPER)
            set_target_properties(${target_name}
                PROPERTIES
                    "RUNTIME_OUTPUT_DIRECTORY_${CONFIG_UPPER}" "${CMAKE_BINARY_DIR}/${config}")
        endforeach()
    else()
        set_target_properties(${target_name}
            PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    endif()
endfunction()

if((BUILD_LAUNCHER AND BUILD_GUI_LAUNCHER) OR BUILD_INSTALLER)
    if(WIN32)
        add_library(pyappexec_win32_ui STATIC gui/win32/NativeWindow.cpp)
        target_include_directories(pyappexec_win32_ui PUBLIC include)
        target_compile_definitions(pyappexec_win32_ui PUBLIC UNICODE _UNICODE)
        target_link_libraries(pyappexec_win32_ui PUBLIC comctl32 user32 gdi32 shell32 ole32 uuid)
        configure_file(${CMAKE_SOURCE_DIR}/resources/win/native_gui.rc.in
                       ${CMAKE_BINARY_DIR}/native_gui.rc @ONLY)

        function(configure_native_gui target_name)
            target_sources(${target_name} PRIVATE ${CMAKE_BINARY_DIR}/native_gui.rc)
            target_link_libraries(${target_name} PRIVATE pyappexec_win32_ui)
            set_target_properties(${target_name} PROPERTIES
                WIN32_EXECUTABLE TRUE AUTOMOC OFF AUTORCC OFF)
            if(MSVC)
                # The resource contains the application manifest, including DPI
                # awareness and the v6 common-controls dependency.
                target_link_options(${target_name} PRIVATE /MANIFEST:NO)
            elseif(MINGW)
                target_link_options(${target_name} PRIVATE -municode)
            endif()
        endfunction()
    else()
        set(QT_MIN_VERSION 6.0)
        if(_PYAPPEXEC_VCPKG_PREFIX)
            list(APPEND CMAKE_PREFIX_PATH
                "${_PYAPPEXEC_VCPKG_PREFIX}/share/qt"
                "${_PYAPPEXEC_VCPKG_PREFIX}/share/Qt"
                "${_PYAPPEXEC_VCPKG_PREFIX}/share/qt6"
                "${_PYAPPEXEC_VCPKG_PREFIX}/share/Qt6"
                "${_PYAPPEXEC_VCPKG_PREFIX}/share/qtbase")
        endif()
        find_package(Qt6 ${QT_MIN_VERSION} COMPONENTS Widgets QUIET)
        if(NOT Qt6_FOUND)
            message(FATAL_ERROR
                "Qt6 was not found. Install Qt Widgets or set Qt6_DIR/CMAKE_PREFIX_PATH.")
        endif()
    endif()
endif()

if(NOT WIN32 AND (BUILD_LAUNCHER OR BUILD_INSTALLER))
    if(NOT PKG_CONFIG_EXECUTABLE)
        set(_PYAPPEXEC_PKGCONF_HINTS)
        if(_PYAPPEXEC_VCPKG_ROOT AND _PYAPPEXEC_VCPKG_TRIPLET)
            list(APPEND _PYAPPEXEC_PKGCONF_HINTS
                "${_PYAPPEXEC_VCPKG_PREFIX}/tools/pkgconf"
                "${_PYAPPEXEC_VCPKG_ROOT}/downloads/tools/pkgconf/${_PYAPPEXEC_VCPKG_TRIPLET}"
            )
        endif()
        find_program(PKG_CONFIG_EXECUTABLE
            NAMES pkgconf pkg-config
            HINTS ${_PYAPPEXEC_PKGCONF_HINTS}
        )
    endif()

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
endif()

if(BUILD_LAUNCHER OR BUILD_INSTALLER)
    # Both the installer and the launcher inspect metadata before Python is available.
    find_package(tomlplusplus 3.4 CONFIG QUIET)
    if(NOT TARGET tomlplusplus::tomlplusplus)
        include(FetchContent)
        if(POLICY CMP0135)
            cmake_policy(SET CMP0135 NEW)
        endif()
        FetchContent_Declare(tomlplusplus
            URL https://codeload.github.com/marzer/tomlplusplus/tar.gz/refs/tags/v3.4.0
            URL_HASH SHA256=8517f65938a4faae9ccf8ebb36631a38c1cadfb5efa85d9a72e15b9e97d25155)
        FetchContent_MakeAvailable(tomlplusplus)
    endif()
    add_library(pyappexec_config STATIC
        lib/PythonProject.cpp
        lib/INIReader.cpp
        lib/SpecConfig.cpp
        lib/AppPaths.cpp
        lib/FileUtils.cpp
    )
    target_include_directories(pyappexec_config PUBLIC include)
    target_link_libraries(pyappexec_config PRIVATE tomlplusplus::tomlplusplus)
    if(WIN32)
        target_link_libraries(pyappexec_config PUBLIC bcrypt)
    else()
        target_link_libraries(pyappexec_config PUBLIC PkgConfig::GIO)
    endif()
    set_target_properties(pyappexec_config PROPERTIES AUTOMOC OFF AUTORCC OFF)
endif()

if(BUILD_LAUNCHER)
    find_package(Boost REQUIRED COMPONENTS filesystem)
    find_package(spdlog CONFIG REQUIRED)
    find_package(CURL REQUIRED)
    find_package(LibArchive REQUIRED)
    if(NOT TARGET LibArchive::LibArchive)
        add_library(LibArchive::LibArchive UNKNOWN IMPORTED)
        set_target_properties(LibArchive::LibArchive PROPERTIES
            IMPORTED_LOCATION "${LibArchive_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${LibArchive_INCLUDE_DIRS}")
    endif()
    find_package(Threads REQUIRED)

    set(LAUNCHER_RESOURCES "")
    if(WIN32)
        configure_file(${CMAKE_SOURCE_DIR}/resources/win/launcher_resources.rc.in
                       ${CMAKE_BINARY_DIR}/launcher_resources.rc @ONLY)
        set(LAUNCHER_RESOURCES "${CMAKE_BINARY_DIR}/launcher_resources.rc")
        set_source_files_properties("${LAUNCHER_RESOURCES}" PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/get_python_version.py")
    else()
        set(RESOURCE_XML ${CMAKE_CURRENT_SOURCE_DIR}/resources/resources.xml)
        set(GENERATED_RESOURCE_C ${CMAKE_CURRENT_BINARY_DIR}/resources.c)

        set(_PYAPPEXEC_RESOURCE_SOURCE "${GENERATED_RESOURCE_C}")
        set(_PYAPPEXEC_GLIB_TOOL_DIRS)
        if(_PYAPPEXEC_VCPKG_ROOT AND _PYAPPEXEC_VCPKG_TRIPLET)
            list(APPEND _PYAPPEXEC_GLIB_TOOL_DIRS "${_PYAPPEXEC_VCPKG_PREFIX}/tools/glib")
        endif()
        find_program(GLIB_COMPILE_RESOURCES glib-compile-resources HINTS ${_PYAPPEXEC_GLIB_TOOL_DIRS})

        if(GLIB_COMPILE_RESOURCES)
            add_custom_command(
                OUTPUT ${GENERATED_RESOURCE_C}
                COMMAND ${GLIB_COMPILE_RESOURCES}
                        --target=${GENERATED_RESOURCE_C}
                        --generate-source
                        resources.xml
                DEPENDS ${RESOURCE_XML} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/get_python_version.py
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/resources
                COMMENT "Generating GResource source from ${RESOURCE_XML}"
            )
            set_source_files_properties(${GENERATED_RESOURCE_C} PROPERTIES GENERATED TRUE)
        else()
            message(STATUS "glib-compile-resources not found; using pre-generated resources/resources.c")
            set(_PYAPPEXEC_RESOURCE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/resources/resources.c")
        endif()
    endif()

    set(SOURCES
        lib/CliParser.cpp
        lib/ConfigLoader.cpp
        lib/LoggerConfigurator.cpp
        lib/AppBootstrapper.cpp
        lib/Archive.cpp
        lib/LauncherCli.cpp
        lib/PythonManager.cpp
        lib/PythonVersionConstraint.cpp
        lib/ManagedPython.cpp
        lib/Utils.cpp
        lib/Logger.cpp
        ${_PYAPPEXEC_RESOURCE_SOURCE}
    )

    add_library(pyappexec_core STATIC ${SOURCES})
    target_include_directories(pyappexec_core PUBLIC include)
    set_target_properties(pyappexec_core PROPERTIES AUTOMOC OFF AUTORCC OFF)
    target_link_libraries(pyappexec_core PUBLIC
        pyappexec_config Boost::boost Boost::filesystem
        spdlog::spdlog CURL::libcurl LibArchive::LibArchive Threads::Threads)
    if(WIN32)
        target_link_libraries(pyappexec_core PUBLIC shell32)
    else()
        target_link_libraries(pyappexec_core PUBLIC PkgConfig::GIO)
    endif()

    set(LAUNCHER_ICON "")
    if(WIN32)
        configure_file(${CMAKE_SOURCE_DIR}/resources/win/appicon.rc.in ${CMAKE_BINARY_DIR}/appicon.rc @ONLY)
        set(LAUNCHER_ICON ${CMAKE_BINARY_DIR}/appicon.rc)
    endif()

    set(PYAPPEXEC_GUI_SOURCES main.cpp lib/Launcher.cpp ${LAUNCHER_ICON} ${LAUNCHER_RESOURCES})
    if(WIN32)
        list(APPEND PYAPPEXEC_GUI_SOURCES gui/win32/GuiRunner.cpp)
    else()
        list(APPEND PYAPPEXEC_GUI_SOURCES
            gui/MainWindow.cpp
            gui/GuiRunner.cpp
            include/gui/MainWindow.hpp
            resources/qt_resources.qrc)
    endif()

    set(PYAPPEXEC_CLI_SOURCES
        main_cli.cpp
        ${LAUNCHER_ICON}
        ${LAUNCHER_RESOURCES}
    )

    add_executable(pyappexec_cli ${PYAPPEXEC_CLI_SOURCES})
    set_common_runtime_output(pyappexec_cli)
    target_link_libraries(pyappexec_cli PRIVATE pyappexec_core)
    set_target_properties(pyappexec_cli PROPERTIES AUTOMOC OFF AUTORCC OFF)

    if(BUILD_GUI_LAUNCHER)
        add_executable(pyappexec ${PYAPPEXEC_GUI_SOURCES})
        set_common_runtime_output(pyappexec)
        target_link_libraries(pyappexec PRIVATE pyappexec_core)
        if(WIN32)
            configure_native_gui(pyappexec)
        else()
            target_link_libraries(pyappexec PRIVATE Qt6::Widgets)
        endif()
    endif()
endif()

if(BUILD_INSTALLER)
    add_subdirectory(installer)
endif()

if(BUILD_TESTING AND BUILD_LAUNCHER)
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    foreach(version IN ITEMS 1 2)
        add_executable(pyappexec_fixture_tool_v${version} tests/fixture_tool.cpp)
        target_compile_definitions(pyappexec_fixture_tool_v${version} PRIVATE
            FIXTURE_VERSION="${version}.0.0")
        set_target_properties(pyappexec_fixture_tool_v${version} PROPERTIES AUTOMOC OFF AUTORCC OFF)
        set_common_runtime_output(pyappexec_fixture_tool_v${version})
    endforeach()
    add_test(NAME launcher_regressions
        COMMAND ${CMAKE_COMMAND} -E env
            PYAPPEXEC_BUILD_DIR=$<TARGET_FILE_DIR:pyappexec_cli>
            ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_runtime_regressions.py)
    set_tests_properties(launcher_regressions PROPERTIES TIMEOUT 240)
    if(TARGET pyappexec_installer_test_driver AND TARGET pyappexec)
        add_test(NAME installer_regressions
            COMMAND ${CMAKE_COMMAND} -E env
                PYAPPEXEC_BUILD_DIR=$<TARGET_FILE_DIR:pyappexec_cli>
                ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_installer_regressions.py)
        set_tests_properties(installer_regressions PROPERTIES TIMEOUT 240)
    endif()
endif()
