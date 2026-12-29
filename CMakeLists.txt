cmake_minimum_required(VERSION 3.20)
project(LangSwitch VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Portable core logic library (XML/SOAP/command/lpksetup parsers — testable on both Linux & Windows)
add_library(langswitch_logic STATIC
    src/core/catalog.cpp
    src/core/xml_builders.cpp
    src/core/lpksetup_args.cpp
)
target_include_directories(langswitch_logic PUBLIC include)

if(WIN32)
    enable_language(RC)

    add_executable(LangSwitch WIN32
        src/main.cpp
        src/core/os_detect.cpp
        src/core/net_fe3.cpp
        src/core/dism_engine.cpp
        src/core/intl_sync.cpp
        src/core/office_c2r.cpp
        src/core/sys_replace.cpp
        src/gui/theme.cpp
        src/gui/main_window.cpp
        res/LangSwitch.rc
    )

    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set_target_properties(LangSwitch PROPERTIES OUTPUT_NAME "LangSwitch-x86")
    else()
        set_target_properties(LangSwitch PROPERTIES OUTPUT_NAME "LangSwitch-x64")
    endif()

    target_include_directories(LangSwitch PRIVATE include)
    target_link_libraries(LangSwitch PRIVATE
        langswitch_logic
        comctl32
        dwmapi
        uxtheme
        winhttp
        bcrypt
        wintrust
        crypt32
        cabinet
        msi
        shell32
        ole32
        advapi32
        user32
        gdi32
        shlwapi
    )

    # Target Windows 8.0 baseline (0x0602); Win10/11 APIs are loaded dynamically
    target_compile_definitions(LangSwitch PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0602
        NTDDI_VERSION=0x06020000
    )

    if(MSVC)
        # Static CRT (/MT) for zero-dependency portable EXE
        set_property(TARGET LangSwitch PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        set_property(TARGET langswitch_logic PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        target_compile_options(LangSwitch PRIVATE /W4 /utf-8 /permissive-)
        target_link_options(LangSwitch PRIVATE /MANIFEST:NO)
    elseif(MINGW)
        target_compile_options(LangSwitch PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type)
        target_link_options(LangSwitch PRIVATE -municode -static $<$<CONFIG:Release>:-s>)
    endif()
endif()

# Host-native unit tests (runs on Linux or Windows)
enable_testing()
add_executable(langswitch_tests tests/parser_tests.cpp)
target_link_libraries(langswitch_tests PRIVATE langswitch_logic)
if(NOT MSVC)
    target_compile_options(langswitch_tests PRIVATE -Wall -Wextra)
endif()
add_test(NAME langswitch_tests COMMAND langswitch_tests)
