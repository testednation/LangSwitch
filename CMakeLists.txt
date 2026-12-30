cmake_minimum_required(VERSION 3.20)
project(LangSwitch VERSION 0.5.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Portable core logic library (XML/SOAP/command/lpksetup/profile/overlay/i18n — testable on Linux & Windows)
add_library(langswitch_logic STATIC
    src/core/catalog.cpp
    src/core/xml_builders.cpp
    src/core/lpksetup_args.cpp
    src/core/advanced_logic.cpp
    src/core/string_overlay_logic.cpp
    src/gui/i18n.cpp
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
        src/core/advanced_features.cpp
        src/core/string_overlay_win.cpp
        src/gui/theme.cpp
        src/gui/tray_flyout.cpp
        src/gui/main_window.cpp
        res/LangSwitch.rc
    )

    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" LS_PROC_LOWER)
    if(LS_PROC_LOWER MATCHES "arm64|aarch64" OR CMAKE_GENERATOR_PLATFORM MATCHES "ARM64")
        set(LS_ARCH_SUFFIX "arm64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(LS_ARCH_SUFFIX "x86")
    else()
        set(LS_ARCH_SUFFIX "x64")
    endif()
    set_target_properties(LangSwitch PROPERTIES OUTPUT_NAME "LangSwitch-${LS_ARCH_SUFFIX}")

    target_include_directories(LangSwitch PRIVATE include)
    target_link_libraries(LangSwitch PRIVATE
        langswitch_logic
        comctl32
        comdlg32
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

    # Tier-3 Fallback: User-mode PE IAT String Overlay Shim DLL (x64 / x86 / arm64)
    add_library(LangSwitchShim SHARED
        src/shim/langswitch_shim.cpp
    )
    set_target_properties(LangSwitchShim PROPERTIES
        PREFIX ""
        OUTPUT_NAME "langswitch_shim-${LS_ARCH_SUFFIX}"
    )
    target_include_directories(LangSwitchShim PRIVATE include)
    target_link_libraries(LangSwitchShim PRIVATE
        langswitch_logic
        user32
        kernel32
        shlwapi
    )
    target_compile_definitions(LangSwitchShim PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0602
    )

    # Universal launcher stub (LangSwitch.exe) — auto-dispatches to -arm64 / -x64 / -x86
    add_executable(LangSwitchStub WIN32
        src/stub/launcher_stub.cpp
        res/LangSwitch.rc
    )
    set_target_properties(LangSwitchStub PROPERTIES OUTPUT_NAME "LangSwitch")
    target_link_libraries(LangSwitchStub PRIVATE user32 kernel32)
    target_compile_definitions(LangSwitchStub PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0602
    )

    if(MSVC)
        target_compile_options(LangSwitch PRIVATE /W4 /utf-8 /permissive-)
        target_link_options(LangSwitch PRIVATE /MANIFEST:NO)
        target_compile_options(LangSwitchShim PRIVATE /W4 /utf-8 /permissive-)
        target_compile_options(LangSwitchStub PRIVATE /W4 /utf-8 /permissive-)
        target_link_options(LangSwitchStub PRIVATE /MANIFEST:NO)
    elseif(MINGW)
        target_compile_options(LangSwitch PRIVATE -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type)
        target_link_options(LangSwitch PRIVATE -municode -static $<$<CONFIG:Release>:-s>)
        target_compile_options(LangSwitchShim PRIVATE -Wall -Wextra -Wno-cast-function-type)
        target_link_options(LangSwitchShim PRIVATE -static $<$<CONFIG:Release>:-s>)
        target_compile_options(LangSwitchStub PRIVATE -Wall -Wextra -Wno-cast-function-type)
        target_link_options(LangSwitchStub PRIVATE -municode -static $<$<CONFIG:Release>:-s>)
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
