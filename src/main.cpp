#include "langswitch/catalog.hpp"
#include "langswitch/gui.hpp"
#include "langswitch/intl_sync.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/sys_replace.hpp"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

void attach_parent_console_if_available() {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
    }
}

bool invoked_as_lpksetup() {
    wchar_t exe_path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) == 0) return false;
    std::string s = ls::wide_to_utf8(exe_path);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s.ends_with("\\lpksetup.exe") || s == "lpksetup.exe";
}

int run_cli(int argc, LPWSTR* argv) {
    attach_parent_console_if_available();

    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    for (int i = 1; i < argc; ++i) {
        args.push_back(ls::wide_to_utf8(argv[i]));
    }
    if (args.empty()) return 0;

    const std::string& cmd = args[0];

    // Native lpksetup.exe compatibility mode (triggered via IFEO hook or direct System32 replacement)
    if (cmd == "--lpksetup-compat") {
        std::vector<std::string> forwarded(args.begin() + 1, args.end());
        if (forwarded.empty()) {
            return ls::gui::run_main_window(GetModuleHandleW(nullptr), SW_SHOWNORMAL);
        }
        return ls::run_lpksetup_compat_mode(forwarded);
    }
    if (invoked_as_lpksetup()) {
        return ls::run_lpksetup_compat_mode(args);
    }

    if (cmd == "--audit" || cmd == "/audit") {
        auto os = ls::detect_os_info();
        auto off = ls::detect_office_audit();
        auto sys = ls::inspect_system_integration();
        std::cout << "=== LangSwitch System Audit ===\n"
                  << "Build: "
#if defined(_WIN64)
                  << "64-bit (x64)\n"
#else
                  << "32-bit (x86)\n"
#endif
                  << "OS: " << os.product_name << " (" << os.edition_id << ")\n"
                  << "Version: " << os.major << "." << os.minor << "." << os.build << "." << os.ubr
                  << " (" << ls::arch_to_string(os.arch) << ")\n"
                  << "Kernel-MUI-Number-Allowed: " << os.mui_number_allowed
                  << (os.single_language_lock ? " [Single Language Swap Mode]\n" : " [Multi-Language]\n")
                  << "Active UI: " << os.active_ui_lang << " | System Locale: " << os.system_locale << "\n"
                  << "Elevated: " << (os.is_elevated ? "Yes" : "No") << "\n"
                  << "System lpksetup Integration: "
                  << (sys.direct_replaced ? "Direct System32 Replaced" : (sys.ifeo_active ? "IFEO Hook Active" : "Original Microsoft lpksetup.exe"))
                  << "\n";
        if (off.c2r.installed) {
            std::cout << "Office C2R: " << off.c2r.version << " (" << off.c2r.platform
                      << ", " << off.c2r.channel_name << ")\n"
                      << "CDN: " << off.c2r.cdn_base_url << "\n";
        } else {
            std::cout << "Office C2R: Not installed\n";
        }
        return 0;
    }

    if ((cmd == "--download" || cmd == "/download") && args.size() >= 2) {
        auto item = ls::find_language_by_tag(args[1]);
        if (!item) {
            std::cerr << "Unknown language tag: " << args[1] << "\n";
            return 2;
        }
        auto os = ls::detect_os_info();
        ls::DownloadControl ctrl;
        std::string err;
        auto on_prog = [](const ls::ProgressEvent& ev) {
            std::cout << "\r[" << ev.stage << "] " << ev.percent << "% - " << ev.message << "        " << std::flush;
        };
        auto on_log = [](const std::string& t, const std::string& m) {
            std::cout << "\n[" << t << "] " << m << "\n";
        };

        bool any_ok = false;
        std::string cbs_path;
        if (ls::download_cbs_lp_inline(*item, os, ctrl, cbs_path, on_prog, on_log, err)) {
            any_ok = true;
            std::cout << "\nCached CBS LP: " << cbs_path << "\n";
        } else {
            std::cout << "\nCBS note: " << err << "\n";
        }

        if (os.family == ls::OsFamily::Win10Modern || os.family == ls::OsFamily::Win11) {
            std::vector<std::string> lxp_files;
            if (ls::download_lxp_inline(*item, os, ctrl, lxp_files, on_prog, on_log, err)) {
                any_ok = true;
                std::cout << "\nCached " << lxp_files.size() << " LXP package(s).\n";
            } else {
                std::cerr << "\nLXP download error: " << err << "\n";
            }
        }
        return any_ok ? 0 : 1;
    }

    if ((cmd == "--apply" || cmd == "/apply") && args.size() >= 2) {
        auto os = ls::detect_os_info();
        auto off = ls::detect_office_audit();
        ls::SyncOptions opts;
        opts.target_bcp47 = args[1];
        opts.fallback_bcp47 = os.active_ui_lang;
        opts.remove_old_language = os.single_language_lock;
        std::atomic<bool> cancel{false};
        std::string err;
        bool ok = ls::execute_full_language_switch(
            opts, os, off, cancel,
            [](const ls::ProgressEvent& ev) {
                std::cout << "[" << ev.stage << "] " << ev.percent << "% " << ev.message << "\n";
            },
            [](const std::string& t, const std::string& m) {
                std::cout << "[" << t << "] " << m << "\n";
            },
            err);
        if (!ok) {
            std::cerr << "Apply failed: " << err << "\n";
            return 1;
        }
        return 0;
    }

    if (cmd == "--replace-lpksetup") {
        bool direct = (args.size() >= 2 && (args[1] == "--direct" || args[1] == "/direct"));
        std::string err;
        bool ok = ls::install_lpksetup_replacement(
            direct ? ls::SystemReplaceMode::DirectFileReplace : ls::SystemReplaceMode::IfeoHook,
            [](const std::string& t, const std::string& m) { std::cout << "[" << t << "] " << m << "\n"; },
            err);
        if (!ok) {
            std::cerr << "Replacement failed: " << err << "\n";
            return 1;
        }
        return 0;
    }

    if (cmd == "--restore-system-files") {
        std::string err;
        bool ok = ls::restore_original_system_files(
            [](const std::string& t, const std::string& m) { std::cout << "[" << t << "] " << m << "\n"; },
            err);
        if (!ok) {
            std::cerr << "Restore failed: " << err << "\n";
            return 1;
        }
        return 0;
    }

    std::cout << "LangSwitch CLI Usage:\n"
              << "  LangSwitch.exe                                  Launch native Win32 GUI\n"
              << "  LangSwitch.exe --audit                          Audit OS, Single Language lock & Office\n"
              << "  LangSwitch.exe --download <bcp47>               Download CBS LP & LXP inline\n"
              << "  LangSwitch.exe --apply <bcp47>                  Apply full-stack language switch\n"
              << "  LangSwitch.exe --replace-lpksetup [--direct]    Hook (IFEO) or replace System32\\lpksetup.exe\n"
              << "  LangSwitch.exe --restore-system-files           Restore original Windows lpksetup.exe\n"
              << "  LangSwitch.exe --lpksetup-compat <args...>      Run lpksetup.exe compatibility shim\n";
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int exit_code = 0;
    if (argv && argc > 1) {
        exit_code = run_cli(argc, argv);
    } else {
        exit_code = ls::gui::run_main_window(hInstance, nCmdShow);
    }
    if (argv) LocalFree(argv);
    return exit_code;
}
