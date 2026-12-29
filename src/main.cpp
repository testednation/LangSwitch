#include "langswitch/advanced_features.hpp"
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
    auto on_log = [](const std::string& t, const std::string& m) { std::cout << "[" << t << "] " << m << "\n"; };
    auto on_prog = [](const ls::ProgressEvent& ev) {
        std::cout << "\r[" << ev.stage << "] " << ev.percent << "% - " << ev.message << "        " << std::flush;
    };

    if (cmd == "--lpksetup-compat") {
        std::vector<std::string> forwarded(args.begin() + 1, args.end());
        if (forwarded.empty()) return ls::gui::run_main_window(GetModuleHandleW(nullptr), SW_SHOWNORMAL);
        return ls::run_lpksetup_compat_mode(forwarded);
    }
    if (invoked_as_lpksetup()) {
        return ls::run_lpksetup_compat_mode(args);
    }

    if (cmd == "--audit" || cmd == "/audit") {
        auto os = ls::detect_os_info();
        auto off = ls::detect_office_audit();
        auto sys = ls::inspect_system_integration();
        std::cout << "=== LangSwitch v0.2.0 System Audit ===\n"
                  << "Build: "
#if defined(_M_ARM64) || defined(__aarch64__)
                  << "ARM64\n"
#elif defined(_WIN64)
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
                  << (sys.direct_replaced ? "Direct System32 Replaced"
                      : (sys.overwritten_by_wu ? "OVERWRITTEN BY WINDOWS UPDATE (backup intact)"
                         : (sys.ifeo_active ? "IFEO Hook Active" : "Original Microsoft lpksetup.exe")))
                  << "\n";
        if (off.c2r.installed) {
            std::cout << "Office C2R: " << off.c2r.version << " (" << off.c2r.platform
                      << ", " << off.c2r.channel_name << ")\n";
        } else {
            std::cout << "Office C2R: Not installed\n";
        }
        return 0;
    }

    std::string err;
    if ((cmd == "--download" || cmd == "/download") && args.size() >= 2) {
        auto item = ls::find_language_by_tag(args[1]);
        if (!item) { std::cerr << "Unknown language tag: " << args[1] << "\n"; return 2; }
        auto os = ls::detect_os_info();
        ls::DownloadControl ctrl;
        bool any_ok = false;
        std::string cbs_path;
        if (ls::download_cbs_lp_inline(*item, os, ctrl, cbs_path, on_prog, on_log, err)) any_ok = true;
        if (os.family == ls::OsFamily::Win10Modern || os.family == ls::OsFamily::Win11) {
            std::vector<std::string> lxp;
            if (ls::download_lxp_inline(*item, os, ctrl, lxp, on_prog, on_log, err)) any_ok = true;
        }
        std::cout << "\n";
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
        if (!ls::execute_full_language_switch(opts, os, off, cancel, on_prog, on_log, err)) {
            std::cerr << "\nApply failed: " << err << "\n";
            return 1;
        }
        std::cout << "\n";
        return 0;
    }

    if (cmd == "--sync-uwp" && args.size() >= 2) {
        ls::DownloadControl ctrl;
        return ls::sync_inbox_uwp_language_resources(args[1], ls::detect_os_info(), ctrl, on_prog, on_log, err) ? 0 : 1;
    }
    if (cmd == "--boot-winre" && args.size() >= 2) {
        return ls::localize_bootmgr_and_winre(args[1], ls::detect_os_info(), on_log, err) ? 0 : 1;
    }
    if (cmd == "--repair-lcu") {
        return ls::repair_post_lcu_mixed_strings(ls::detect_os_info(), on_log, err) ? 0 : 1;
    }
    if (cmd == "--offline-wim" && args.size() >= 3) {
        std::atomic<bool> cancel{false};
        std::string cab = args.size() >= 4 ? args[3] : "";
        return ls::service_offline_wim_or_drive(args[1], 1, args[2], cab, cancel, on_prog, on_log, err) ? 0 : 1;
    }
    if (cmd == "--launch-app" && args.size() >= 3) {
        uint32_t cp = args.size() >= 4 ? static_cast<uint32_t>(std::stoul(args[3])) : 0;
        return ls::launch_app_with_language_override(args[2], "", args[1], cp, on_log, err) ? 0 : 1;
    }
    if (cmd == "--reclaim") {
        auto items = ls::audit_language_disk_usage(ls::detect_os_info(), ls::detect_office_audit());
        uint64_t freed = ls::reclaim_orphan_language_storage(items, on_log);
        std::cout << "Reclaimed " << (freed / 1048576) << " MB.\n";
        return 0;
    }
    if (cmd == "--repair-office-spellcheck") {
        return ls::repair_office_broken_spellcheck(ls::detect_office_audit().c2r, on_log, err) ? 0 : 1;
    }
    if (cmd == "--export-kit" && args.size() >= 2) {
        return ls::export_langkit_bundle(args[1], ls::detect_os_info(), ls::detect_office_audit(), on_log, err) ? 0 : 1;
    }
    if (cmd == "--import-kit" && args.size() >= 2) {
        return ls::import_langkit_bundle(args[1], on_log, err) ? 0 : 1;
    }
    if (cmd == "--register-shell") {
        return ls::register_shell_context_menus(true, on_log, err) ? 0 : 1;
    }
    if (cmd == "--unregister-shell") {
        return ls::register_shell_context_menus(false, on_log, err) ? 0 : 1;
    }
    if (cmd == "--replace-lpksetup") {
        bool direct = (args.size() >= 2 && (args[1] == "--direct" || args[1] == "/direct"));
        if (!ls::install_lpksetup_replacement(direct ? ls::SystemReplaceMode::DirectFileReplace : ls::SystemReplaceMode::IfeoHook, on_log, err)) {
            std::cerr << "Replacement failed: " << err << "\n";
            return 1;
        }
        return 0;
    }
    if (cmd == "--restore-system-files") {
        if (!ls::restore_original_system_files(on_log, err)) {
            std::cerr << "Restore failed: " << err << "\n";
            return 1;
        }
        return 0;
    }

    std::cout << "LangSwitch v0.2.0 CLI Usage:\n"
              << "  LangSwitch.exe                                  Launch native Win32 GUI\n"
              << "  LangSwitch.exe --audit                          Audit OS, Single Language lock, Office & lpksetup\n"
              << "  LangSwitch.exe --download <bcp47>               Download CBS LP & LXP inline\n"
              << "  LangSwitch.exe --apply <bcp47>                  Apply full-stack language switch\n"
              << "  LangSwitch.exe --sync-uwp <bcp47>               Sync Inbox UWP app split language packs\n"
              << "  LangSwitch.exe --boot-winre <bcp47>             Localize BootMgr & WinRE recovery\n"
              << "  LangSwitch.exe --repair-lcu                     Trigger post-LCU mixed string repair\n"
              << "  LangSwitch.exe --offline-wim <path> <tag> [cab] Pre-localize offline WIM or mounted drive\n"
              << "  LangSwitch.exe --launch-app <tag> <exe> [cp]    Per-app language / legacy codepage launch\n"
              << "  LangSwitch.exe --reclaim                        Audit & reclaim orphan language cache\n"
              << "  LangSwitch.exe --repair-office-spellcheck       Fix broken Office proofing/spellcheck\n"
              << "  LangSwitch.exe --export-kit <dir> / --import-kit <dir>\n"
              << "  LangSwitch.exe --register-shell / --unregister-shell\n"
              << "  LangSwitch.exe --replace-lpksetup [--direct]    Hook (IFEO) or replace System32\\lpksetup.exe\n"
              << "  LangSwitch.exe --restore-system-files           Restore original Windows lpksetup.exe\n";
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
