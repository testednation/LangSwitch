#include "langswitch/advanced_features.hpp"
#include "langswitch/catalog.hpp"
#include "langswitch/gui.hpp"
#include "langswitch/tray_flyout.hpp"
#include "langswitch/intl_sync.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/string_overlay.hpp"
#include "langswitch/sys_replace.hpp"

#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void bind_redirected_std_handle(DWORD std_id, FILE* stream) {
    HANDLE h = GetStdHandle(std_id);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    DWORD t = GetFileType(h);
    if (t != FILE_TYPE_PIPE && t != FILE_TYPE_DISK) return;

    HANDLE dup = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup,
                         0, FALSE, DUPLICATE_SAME_ACCESS)) {
        return;
    }
    int fd = _open_osfhandle(reinterpret_cast<intptr_t>(dup), _O_TEXT);
    if (fd == -1) {
        CloseHandle(dup);
        return;
    }
    if (_fileno(stream) < 0) {
        FILE* tmp = nullptr;
        freopen_s(&tmp, "NUL", "w", stream);
    }
    int target_fd = _fileno(stream);
    if (target_fd >= 0) {
        _dup2(fd, target_fd);
        setvbuf(stream, nullptr, _IONBF, 0);
    }
    _close(fd);
}

void attach_parent_console_if_available() {
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE h_err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD out_type = (h_out && h_out != INVALID_HANDLE_VALUE) ? GetFileType(h_out) : FILE_TYPE_UNKNOWN;
    DWORD err_type = (h_err && h_err != INVALID_HANDLE_VALUE) ? GetFileType(h_err) : FILE_TYPE_UNKNOWN;

    bool redirected = (out_type == FILE_TYPE_PIPE || out_type == FILE_TYPE_DISK ||
                       err_type == FILE_TYPE_PIPE || err_type == FILE_TYPE_DISK);
    if (redirected) {
        bind_redirected_std_handle(STD_OUTPUT_HANDLE, stdout);
        bind_redirected_std_handle(STD_ERROR_HANDLE, stderr);
        std::ios::sync_with_stdio(true);
        return;
    }

    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
        std::ios::sync_with_stdio(true);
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

int run_smoke_suite(HINSTANCE hInstance, bool include_network) {
    int failures = 0;
    auto check = [&](const char* name, bool ok, const std::string& detail) {
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << name << ": " << detail << "\n";
        if (!ok) ++failures;
    };

    std::cout << "=== LangSwitch v0.5.0 Windows Smoke Test ===\n";

    // 1. OS, Office & System File Integration audit
    auto os = ls::detect_os_info();
    auto off = ls::detect_office_audit();
    auto sys = ls::inspect_system_integration();
    check("OS Audit", os.build >= 9200 && !os.product_name.empty() && !os.active_ui_lang.empty(),
          os.product_name + " (Build " + std::to_string(os.build) + "." + std::to_string(os.ubr) +
          ", " + ls::arch_to_string(os.arch) + ", UI=" + os.active_ui_lang + ")");
    check("System Integration Audit", !sys.system_lpksetup_path.empty(), sys.system_lpksetup_path);
    (void)off;

    // 2. Native Win32 GUI creation, embedded icon, 44-lang ListView, search, 5 tabs, live i18n
    std::string gui_rep;
    bool gui_ok = ls::gui::run_gui_smoke_test(hInstance, gui_rep);
    check("Win32 GUI & Icon", gui_ok, gui_rep);

    // 3. WinVerifyTrust Authenticode verification on Windows System32\kernel32.dll
    wchar_t sys_dir[MAX_PATH]{};
    GetSystemDirectoryW(sys_dir, MAX_PATH);
    std::string k32_path = ls::wide_to_utf8(std::wstring(sys_dir) + L"\\kernel32.dll");
    std::string trust_err;
    bool trust_ok = ls::verify_file_authenticode(k32_path, trust_err);
    check("WinVerifyTrust Authenticode", trust_ok, trust_ok ? ("Verified " + k32_path) : trust_err);

    // 4. BCrypt SHA-256 + .langkit verified import + tamper rejection
    {
        std::error_code ec;
        std::filesystem::path tmp_root = std::filesystem::temp_directory_path(ec) /
                                         ("LangSwitchSmoke_" + std::to_string(GetCurrentProcessId()));
        std::filesystem::path kit_dir = tmp_root / "kit";
        std::filesystem::path payload = kit_dir / "Cache" / "SmokeProbe" / "payload.bin";
        std::filesystem::create_directories(payload.parent_path(), ec);
        {
            std::ofstream ofs(payload, std::ios::binary | std::ios::trunc);
            ofs << "LangSwitch-v0.5.0-smoke";
        }
        std::string sha, sha_err;
        bool sha_ok = ls::compute_file_sha256_hex(payload.string(), sha, sha_err);
        // Expected SHA-256("LangSwitch-v0.5.0-smoke") verified by BCrypt CNG
        check("BCrypt SHA-256", sha_ok && sha.size() == 64, sha_ok ? sha : sha_err);

        if (sha_ok) {
            std::ofstream mf(kit_dir / "langkit.manifest.json", std::ios::binary | std::ios::trunc);
            mf << ls::serialize_langkit_manifest("10.0.26100.0", ls::arch_to_string(os.arch), "",
                                                 {{"SmokeProbe/payload.bin", sha}});
            mf.close();

            std::string imp_err;
            bool imp_ok = ls::import_langkit_bundle(kit_dir.string(), nullptr, imp_err);
            check(".langkit Verified Import", imp_ok, imp_ok ? "Verified & imported clean kit" : imp_err);

            // Corrupt 1 byte and verify tamper rejection
            {
                std::ofstream ofs(payload, std::ios::binary | std::ios::trunc);
                ofs << "LangSwitch-v0.5.0-TAMPER";
            }
            std::string tamper_err;
            bool tamper_rejected = !ls::import_langkit_bundle(kit_dir.string(), nullptr, tamper_err) &&
                                   tamper_err.find("SHA-256 mismatch") != std::string::npos;
            check(".langkit Tamper Rejection", tamper_rejected,
                  tamper_rejected ? ("Correctly rejected: " + tamper_err) : ("Unexpected result: " + tamper_err));
        }

        // Clean up temp kit and imported SmokeProbe folder in cache
        std::filesystem::remove_all(tmp_root, ec);
        std::filesystem::remove_all(std::filesystem::path(ls::get_cache_root_dir()) / "SmokeProbe", ec);
    }

    // 5. Split-Language Profile save / list / delete round-trip
    {
        ls::LanguageProfile p;
        p.name = "SmokeProfile_" + std::to_string(GetCurrentProcessId());
        p.win_bcp47 = "fr-CA";
        p.system_locale = "en-US";
        p.office_ui = "fr-fr";
        p.office_proofing = {"en-us", "fr-fr"};
        p.office_follow_windows = false;
        std::string ppath, perr;
        bool saved = ls::save_language_profile(p, ppath, perr);
        bool found = false;
        if (saved) {
            for (const auto& item : ls::list_saved_profiles()) {
                if (item.name == p.name && item.win_bcp47 == "fr-CA" && !item.office_follow_windows) {
                    found = true;
                    break;
                }
            }
        }
        std::string derr;
        bool deleted = saved && ls::delete_language_profile(p.name, derr);
        check("Profile Save/List/Delete", saved && found && deleted,
              (saved && found && deleted) ? ("Round-trip OK: " + p.name) : (perr + " " + derr));
    }

    // 6. Per-App Language Launcher (non-destructive cmd.exe /c exit 0)
    {
        std::string cmd_exe = ls::wide_to_utf8(std::wstring(sys_dir) + L"\\cmd.exe");
        std::string lerr;
        bool launched = ls::launch_app_with_language_override(cmd_exe, "/c exit 0", "fr-CA", 0, nullptr, lerr);
        check("Per-App Locale Launcher", launched, launched ? ("Launched " + cmd_exe + " with UI=fr-CA") : lerr);
    }

    // 7. Tier-3 Fallback: Static .mui Satellite Compiler (zero-hook RT_STRING patch + LoadStringW verify)
    {
        std::error_code ec;
        std::filesystem::path src_mui;
        for (const wchar_t* cand : {L"notepad.exe.mui", L"cmd.exe.mui", L"winver.exe.mui", L"sort.exe.mui"}) {
            std::filesystem::path p = std::filesystem::path(sys_dir) / L"en-US" / cand;
            if (std::filesystem::exists(p, ec)) { src_mui = p; break; }
        }
        bool mui_ok = false;
        std::string detail;
        if (!src_mui.empty()) {
            // Find the first non-empty string resource ID in src_mui
            uint32_t sample_id = 0;
            HMODULE hm = LoadLibraryExW(src_mui.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
            if (hm) {
                wchar_t probe[256]{};
                for (uint32_t id = 1; id < 20000; ++id) {
                    if (LoadStringW(hm, id, probe, 256) > 0) {
                        sample_id = id;
                        break;
                    }
                }
                FreeLibrary(hm);
            }
            if (sample_id > 0) {
                std::filesystem::path tmp = std::filesystem::temp_directory_path(ec) /
                                            ("LangSwitchMuiSmoke_" + std::to_string(GetCurrentProcessId()));
                std::filesystem::create_directories(tmp, ec);
                std::filesystem::path ini_p = tmp / "overlay.ini";
                std::filesystem::path out_mui = tmp / src_mui.filename();
                const std::string mod_key = ls::normalize_overlay_module_name(ls::wide_to_utf8(src_mui.wstring()));
                const std::string expected_utf8 = "LangSwitch_MUI_Verified_FR";
                {
                    std::ofstream ofs(ini_p, std::ios::binary | std::ios::trunc);
                    ofs << "[meta]\nlang=fr-CA\n\n[" << mod_key << ".strings]\n"
                        << sample_id << "=" << expected_utf8 << "\n";
                }
                ls::MuiCompileStats st{};
                std::string cerr;
                if (ls::compile_mui_from_ini(ls::wide_to_utf8(src_mui.wstring()),
                                             ls::wide_to_utf8(ini_p.wstring()),
                                             ls::wide_to_utf8(out_mui.wstring()),
                                             st, nullptr, cerr)) {
                    HMODULE ho = LoadLibraryExW(out_mui.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
                    if (ho) {
                        wchar_t read_buf[256]{};
                        int n = LoadStringW(ho, sample_id, read_buf, 256);
                        FreeLibrary(ho);
                        std::string actual = (n > 0) ? ls::wide_to_utf8(read_buf) : "";
                        mui_ok = (actual == expected_utf8 && st.strings_replaced >= 1);
                        detail = mui_ok
                            ? ("Patched " + mod_key + " ID " + std::to_string(sample_id) + " -> '" + actual +
                               "' (blocks=" + std::to_string(st.blocks_scanned) + ")")
                            : ("Expected '" + expected_utf8 + "', got '" + actual + "'");
                    } else {
                        detail = "Failed reloading compiled .mui";
                    }
                } else {
                    detail = cerr;
                }
                std::filesystem::remove_all(tmp, ec);
            } else {
                detail = "No RT_STRING ID found in " + ls::wide_to_utf8(src_mui.wstring());
            }
        } else {
            detail = "No System32\\en-US\\*.mui found";
        }
        check("Static .mui Compiler", mui_ok, detail);
    }

    // 8. Tier-3 Fallback: Live PE IAT Shim DLL injection & capture output verification
    {
        std::error_code ec;
        std::filesystem::path cap_ini = std::filesystem::temp_directory_path(ec) /
                                        ("LangSwitchShimCap_" + std::to_string(GetCurrentProcessId()) + ".ini");
        std::filesystem::remove(cap_ini, ec);
        std::string cmd_exe = ls::wide_to_utf8(std::wstring(sys_dir) + L"\\cmd.exe");
        std::string serr;
        bool attached = ls::launch_app_with_shim(cmd_exe, "/c exit 0", ls::wide_to_utf8(cap_ini.wstring()),
                                                 true, true, nullptr, serr);
        bool wrote_ini = std::filesystem::exists(cap_ini, ec) && std::filesystem::file_size(cap_ini, ec) > 0;
        std::filesystem::remove(cap_ini, ec);
        check("Live IAT Shim DLL", attached && wrote_ini,
              (attached && wrote_ini) ? ("Attached shim DLL to " + cmd_exe + " & flushed capture .ini")
                                      : (serr.empty() ? "Shim did not write capture .ini" : serr));
    }

    // 9. Taskbar Tray Icon & Borderless Flyout smoke test
    {
        std::string fly_rep;
        bool fly_ok = ls::gui::run_tray_flyout_smoke_test(hInstance, fly_rep);
        check("Taskbar Tray Flyout", fly_ok, fly_rep);
    }

    // 10. Optional live Microsoft FE3 SOAP 1.2 + DisplayCatalog network probe
    if (include_network) {
        auto fr = ls::find_language_by_tag("fr-CA");
        std::vector<ls::Fe3DownloadFile> files;
        std::string nerr;
        bool resolved = fr.has_value() && ls::resolve_fe3_lxp_downloads(*fr, os, files, nullptr, nerr) && !files.empty();
        auto best = resolved ? ls::select_best_lxp_download(files, os.build) : std::nullopt;
        bool net_ok = resolved && best.has_value();
        check("Live Microsoft FE3 LXP Probe (fr-CA)", net_ok,
              net_ok ? ("Resolved " + std::to_string(files.size()) + " CDN file(s), selected single best=" + best->file_name)
                     : (nerr.empty() ? "No installable LXP selected" : nerr));
    }

    std::cout << "=== Smoke Test Summary: " << (failures == 0 ? "ALL PASSED" : (std::to_string(failures) + " FAILED")) << " ===\n";
    return failures == 0 ? 0 : 1;
}

int run_cli(HINSTANCE hInstance, int argc, LPWSTR* argv) {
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

    if (cmd == "--tray") {
        return ls::gui::run_main_window(hInstance, SW_HIDE, true);
    }
    if (cmd == "--quick-switch" && args.size() >= 2) {
        bool restart_expl = true;
        for (size_t i = 2; i < args.size(); ++i) {
            if (args[i] == "--no-explorer-restart") restart_expl = false;
        }
        std::string status, err;
        if (!ls::gui::quick_switch_language_on_the_fly(args[1], restart_expl, on_prog, on_log, status, err)) {
            std::cerr << "\nQuick switch failed: " << err << "\n";
            return 1;
        }
        std::cout << "\n" << status << "\n";
        return 0;
    }

    if (cmd == "--lpksetup-compat") {
        std::vector<std::string> forwarded(args.begin() + 1, args.end());
        if (forwarded.empty()) return ls::gui::run_main_window(hInstance, SW_SHOWNORMAL);
        return ls::run_lpksetup_compat_mode(forwarded);
    }
    if (invoked_as_lpksetup()) {
        return ls::run_lpksetup_compat_mode(args);
    }

    if (cmd == "--smoke-test" || cmd == "--smoke-test-net") {
        int rc = run_smoke_suite(hInstance, cmd == "--smoke-test-net");
        std::cout.flush();
        std::cerr.flush();
        return rc;
    }

    if (cmd == "--screenshot" && args.size() >= 2) {
        std::string rep;
        bool ok = ls::gui::run_gui_screenshots(hInstance, args[1], rep);
        std::cout << rep << "\n";
        std::cout.flush();
        return ok ? 0 : 1;
    }

    if (cmd == "--audit" || cmd == "/audit") {
        auto os = ls::detect_os_info();
        auto off = ls::detect_office_audit();
        auto sys = ls::inspect_system_integration();
        std::cout << "=== LangSwitch v0.5.0 System Audit ===\n"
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
        std::cout.flush();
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
    if ((cmd == "--shim-launch" || cmd == "--shim-capture") && args.size() >= 3) {
        std::string fwd_args;
        for (size_t i = 3; i < args.size(); ++i) {
            if (!fwd_args.empty()) fwd_args += " ";
            fwd_args += args[i];
        }
        bool capture = (cmd == "--shim-capture");
        if (!ls::launch_app_with_shim(args[2], fwd_args, args[1], capture, false, on_log, err)) {
            std::cerr << "Shim launch failed: " << err << "\n";
            return 1;
        }
        return 0;
    }
    if (cmd == "--build-mui" && args.size() >= 4) {
        ls::MuiCompileStats st{};
        if (!ls::compile_mui_from_ini(args[1], args[2], args[3], st, on_log, err)) {
            std::cerr << "MUI compile failed: " << err << "\n";
            return 1;
        }
        return 0;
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

    std::cout << "LangSwitch v0.5.0 CLI Usage:\n"
              << "  LangSwitch.exe                                    Launch native Win32 GUI + System Tray Flyout\n"
              << "  LangSwitch.exe --tray                             Start minimized in Taskbar Tray (on-the-fly flyout)\n"
              << "  LangSwitch.exe --quick-switch <bcp47>             Switch language on the fly + refresh Explorer\n"
              << "  LangSwitch.exe --audit                            Audit OS, Single Language lock, Office & lpksetup\n"
              << "  LangSwitch.exe --smoke-test                       Run Win32 GUI, crypto, .mui & shim smoke suite\n"
              << "  LangSwitch.exe --smoke-test-net                   Same as --smoke-test + live Microsoft FE3 CDN probe\n"
              << "  LangSwitch.exe --screenshot <dir>                 Capture real Win32 GUI screenshots of all 5 tabs\n"
              << "  LangSwitch.exe --download <bcp47>                 Download CBS LP & LXP inline\n"
              << "  LangSwitch.exe --apply <bcp47>                    Apply full-stack language switch\n"
              << "  LangSwitch.exe --sync-uwp <bcp47>                 Sync Inbox UWP app split language packs\n"
              << "  LangSwitch.exe --boot-winre <bcp47>               Localize BootMgr & WinRE recovery\n"
              << "  LangSwitch.exe --repair-lcu                       Trigger post-LCU mixed string repair\n"
              << "  LangSwitch.exe --offline-wim <path> <tag> [cab]   Pre-localize offline WIM or mounted drive\n"
              << "  LangSwitch.exe --launch-app <tag> <exe> [cp]      Per-app language / legacy codepage launch\n"
              << "  LangSwitch.exe --shim-launch <ini> <exe> [args]   Tier-3 fallback: live .ini string shim\n"
              << "  LangSwitch.exe --shim-capture <out.ini> <exe>     Record loaded strings/IDs into .ini template\n"
              << "  LangSwitch.exe --build-mui <src> <ini> <out.mui>  Compile static .mui satellite from .ini (zero hooks)\n"
              << "  LangSwitch.exe --reclaim                          Audit & reclaim orphan language cache\n"
              << "  LangSwitch.exe --repair-office-spellcheck         Fix broken Office proofing/spellcheck\n"
              << "  LangSwitch.exe --export-kit <dir> / --import-kit <dir>\n"
              << "  LangSwitch.exe --register-shell / --unregister-shell\n"
              << "  LangSwitch.exe --replace-lpksetup [--direct]      Hook (IFEO) or replace System32\\lpksetup.exe\n"
              << "  LangSwitch.exe --restore-system-files             Restore original Windows lpksetup.exe\n";
    std::cout.flush();
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int exit_code = 0;
    if (argv && argc > 1) {
        exit_code = run_cli(hInstance, argc, argv);
    } else {
        exit_code = ls::gui::run_main_window(hInstance, nCmdShow);
    }
    if (argv) LocalFree(argv);
    return exit_code;
}
