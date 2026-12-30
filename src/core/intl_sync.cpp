#include "langswitch/intl_sync.hpp"

#include "langswitch/catalog.hpp"
#include "langswitch/dism_engine.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/xml_builders.hpp"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ls {

namespace {

std::string timestamp_slug() {
    std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &now);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                  tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    return buf;
}

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::wstring build_reg_multi_sz(const std::string& first, const std::string& second) {
    std::wstring multi = utf8_to_wide(first);
    multi.push_back(L'\0');
    if (!second.empty() && _stricmp(second.c_str(), first.c_str()) != 0) {
        multi += utf8_to_wide(second);
        multi.push_back(L'\0');
    }
    multi.push_back(L'\0');
    return multi;
}

bool write_reg_multi_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const std::wstring& multi) {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG r = RegSetValueExW(hkey, value_name, 0, REG_MULTI_SZ,
                            reinterpret_cast<const BYTE*>(multi.data()),
                            static_cast<DWORD>(multi.size() * sizeof(wchar_t)));
    RegCloseKey(hkey);
    return r == ERROR_SUCCESS;
}

bool write_reg_sz(HKEY root, const wchar_t* subkey, const wchar_t* value_name, const std::wstring& val) {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG r = RegSetValueExW(hkey, value_name, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(val.c_str()),
                            static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hkey);
    return r == ERROR_SUCCESS;
}

bool write_reg_dword(HKEY root, const wchar_t* subkey, const wchar_t* value_name, DWORD val) {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG r = RegSetValueExW(hkey, value_name, 0, REG_DWORD,
                            reinterpret_cast<const BYTE*>(&val), sizeof(val));
    RegCloseKey(hkey);
    return r == ERROR_SUCCESS;
}

void apply_consistent_locale_and_mui_registry(const std::string& target_bcp47,
                                              const std::string& fallback_bcp47,
                                              bool elevated) {
    const std::wstring single = build_reg_multi_sz(target_bcp47, "");
    const std::wstring multi = build_reg_multi_sz(target_bcp47, fallback_bcp47);

    // User profile UI language & desktop preferred UI lists
    write_reg_multi_sz(HKEY_CURRENT_USER, L"Control Panel\\International\\User Profile", L"Languages", multi);
    write_reg_multi_sz(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"PreferredUILanguages", single);
    write_reg_multi_sz(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"PreferredUILanguagesPending", single);
    write_reg_multi_sz(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\MuiCached", L"MachinePreferredUILanguages", single);

    // Consistent regional format (prevents e.g. Russian dd.MM.yyyy clock next to ENG taskbar)
    uint32_t lcid = 0x0409;
    if (auto item = find_language_by_tag(target_bcp47)) {
        lcid = item->lcid;
    }
    wchar_t lcid8[16]{};
    wchar_t lcid4[16]{};
    swprintf_s(lcid8, L"%08X", lcid);
    swprintf_s(lcid4, L"%04X", lcid & 0xFFFFu);

    write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"LocaleName", utf8_to_wide(target_bcp47));
    write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"Locale", lcid8);
    if (_stricmp(target_bcp47.c_str(), "en-US") == 0) {
        write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"sLanguage", L"ENU");
        write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"sShortDate", L"M/d/yyyy");
        write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"sLongDate", L"dddd, MMMM d, yyyy");
        write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"sShortTime", L"h:mm tt");
        write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"s1159", L"AM");
        write_reg_sz(HKEY_CURRENT_USER, L"Control Panel\\International", L"s2359", L"PM");
    }

    if (elevated) {
        // System-wide MUI & NLS keys (essential on WinPE / Live-USB / Single-Account systems!)
        std::wstring mui_lang_key = L"SYSTEM\\CurrentControlSet\\Control\\MUI\\UILanguages\\" + utf8_to_wide(target_bcp47);
        write_reg_dword(HKEY_LOCAL_MACHINE, mui_lang_key.c_str(), L"LCID", lcid);
        write_reg_dword(HKEY_LOCAL_MACHINE, mui_lang_key.c_str(), L"Type", 0x91);
        write_reg_sz(HKEY_LOCAL_MACHINE, mui_lang_key.c_str(), L"DefaultFallback", L"en-US");

        write_reg_multi_sz(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\MUI\\Settings",
                           L"PreferredUILanguages", single);
        write_reg_sz(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Nls\\Language", L"Default", lcid4);
        write_reg_sz(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Nls\\Language", L"InstallLanguage", lcid4);
        write_reg_multi_sz(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Nls\\Language",
                           L"InstallLanguageFallback", single);
    }

    // Purge stale MuiCache so Explorer reloads localized shell names (e.g. "Этот компьютер" -> "This PC", "Корзина" -> "Recycle Bin")
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\Local Settings\\MuiCache");
    if (elevated) {
        RegDeleteTreeW(HKEY_USERS, L".DEFAULT\\Software\\Classes\\Local Settings\\MuiCache");
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

std::wstring ps_quote(const std::string& s) {
    std::string esc;
    esc.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\'') esc += "''";
        else esc.push_back(c);
    }
    return utf8_to_wide(esc);
}

bool run_hidden_wait(const std::wstring& cmdline, DWORD timeout_ms, DWORD& exit_code_out, std::string& out_text) {
    out_text.clear();
    exit_code_out = 1;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE h_read = nullptr, h_write = nullptr;
    CreatePipe(&h_read, &h_write, &sa, 0);
    if (h_read) SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (h_write) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = h_write;
        si.hStdError = h_write;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    PROCESS_INFORMATION pi{};
    std::wstring mut = cmdline;
    if (!CreateProcessW(nullptr, mut.data(), nullptr, nullptr, h_write ? TRUE : FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        if (h_read) CloseHandle(h_read);
        if (h_write) CloseHandle(h_write);
        return false;
    }
    if (h_write) CloseHandle(h_write);

    if (h_read) {
        char buf[2048];
        DWORD got = 0;
        while (ReadFile(h_read, buf, sizeof(buf), &got, nullptr) && got > 0) {
            if (out_text.size() < 16384) out_text.append(buf, got);
        }
        CloseHandle(h_read);
    }

    WaitForSingleObject(pi.hProcess, timeout_ms);
    GetExitCodeProcess(pi.hProcess, &exit_code_out);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// Direct MUI Deploy for WinPE / Live-USB / SYSTEM-account / stripped Windows builds where
// AppXSvc / DISM CBS servicing is unavailable: extracts official Microsoft *.mui & *.pri files
// straight from the downloaded LXP .appx ZIP archive into %SystemRoot% and registers MUI keys.
bool deploy_lxp_mui_direct(const std::string& appx_path,
                           const std::string& target_bcp47,
                           const LogCallback& on_log,
                           std::string& error_out) {
    std::error_code ec;
    std::filesystem::path tmp_dir = std::filesystem::temp_directory_path(ec) /
                                    ("LangSwitch_DirectMUI_" + std::to_string(GetCurrentProcessId()));
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    if (on_log) {
        on_log("MUI", "Direct MUI Deploy (WinPE / Live-OS fallback): unpacking " +
                      std::filesystem::path(appx_path).filename().string() + "...");
    }

    // Strategy 1: inbox bsdtar (ships on Windows 10 1803+, Windows 11, and WinPE)
    DWORD exit_code = 1;
    std::string proc_out;
    std::wstring tar_cmd = L"tar.exe -xf \"" + utf8_to_wide(appx_path) + L"\" -C \"" + tmp_dir.wstring() + L"\"";
    bool unpacked = run_hidden_wait(tar_cmd, 120000, exit_code, proc_out) && (exit_code == 0);

    // Strategy 2: PowerShell .NET ZipFile (handles .appx extension directly)
    if (!unpacked) {
        std::wstring ps_cmd =
            L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
            L"Add-Type -AssemblyName System.IO.Compression.FileSystem; "
            L"[System.IO.Compression.ZipFile]::ExtractToDirectory('" +
            ps_quote(appx_path) + L"','" + ps_quote(wide_to_utf8(tmp_dir.wstring())) + L"')\"";
        unpacked = run_hidden_wait(ps_cmd, 120000, exit_code, proc_out) && (exit_code == 0);
    }

    if (!unpacked) {
        std::filesystem::remove_all(tmp_dir, ec);
        error_out = "Unable to unpack LXP archive via tar.exe or ZipFile (" + std::to_string(exit_code) + ")";
        return false;
    }

    // If the .appx wrapped inner .cab archives, expand them as well
    std::vector<std::filesystem::path> inner_cabs;
    bool found_mui = false;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(tmp_dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = to_lower_ascii(entry.path().extension().string());
        if (ext == ".mui") found_mui = true;
        else if (ext == ".cab") inner_cabs.push_back(entry.path());
    }
    if (!found_mui && !inner_cabs.empty()) {
        std::filesystem::path cab_out = tmp_dir / "cab_expanded";
        std::filesystem::create_directories(cab_out, ec);
        for (const auto& cab : inner_cabs) {
            std::wstring exp_cmd = L"expand.exe -F:* \"" + cab.wstring() + L"\" \"" + cab_out.wstring() + L"\"";
            run_hidden_wait(exp_cmd, 120000, exit_code, proc_out);
        }
    }

    wchar_t win_dir_buf[MAX_PATH]{};
    GetWindowsDirectoryW(win_dir_buf, MAX_PATH);
    std::filesystem::path win_root(win_dir_buf);
    std::wstring wbcp = utf8_to_wide(target_bcp47);

    uint32_t copied_mui = 0;
    uint32_t copied_pri = 0;

    for (const auto& entry : std::filesystem::recursive_directory_iterator(tmp_dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = to_lower_ascii(entry.path().extension().string());
        if (ext != ".mui" && ext != ".pri") continue;

        std::filesystem::path rel = std::filesystem::relative(entry.path(), tmp_dir, ec);
        std::string rel_str = rel.generic_string();
        std::string rel_low = to_lower_ascii(rel_str);
        std::string fname_low = to_lower_ascii(entry.path().filename().string());

        std::filesystem::path dest;
        size_t wpos = rel_low.find("windows/");
        if (wpos != std::string::npos) {
            dest = win_root / std::filesystem::path(rel_str.substr(wpos + 8));
        } else if (rel_low.rfind("system32/", 0) == 0 || rel_low.rfind("syswow64/", 0) == 0 ||
                   rel_low.rfind("systemresources/", 0) == 0 || rel_low.rfind("systemapps/", 0) == 0 ||
                   rel_low.rfind("branding/", 0) == 0) {
            dest = win_root / rel;
        } else if (ext == ".mui") {
            if (fname_low == "explorer.exe.mui" || fname_low == "regedit.exe.mui" || fname_low == "hh.exe.mui") {
                dest = win_root / wbcp / entry.path().filename();
            } else {
                dest = win_root / L"System32" / wbcp / entry.path().filename();
            }
        } else {
            continue;
        }

        std::filesystem::create_directories(dest.parent_path(), ec);
        if (CopyFileW(entry.path().c_str(), dest.c_str(), FALSE)) {
            if (ext == ".mui") ++copied_mui;
            else ++copied_pri;
        }
    }

    std::filesystem::remove_all(tmp_dir, ec);

    if (copied_mui == 0 && copied_pri == 0) {
        error_out = "LXP archive unpacked but contained 0 deployable .mui/.pri files";
        return false;
    }

    if (on_log) {
        on_log("MUI", "Direct MUI Deploy succeeded: installed " + std::to_string(copied_mui) +
                      " .mui and " + std::to_string(copied_pri) + " .pri satellite file(s) into " +
                      wide_to_utf8(win_root.wstring()));
    }
    return true;
}

bool apply_win10_powershell_language_override(const SyncOptions& opts, const LogCallback& on_log) {
    std::wstring target = ps_quote(opts.target_bcp47);
    std::wstring fb = ps_quote(opts.fallback_bcp47);

    std::wstring script =
        L"$ErrorActionPreference='Continue'; "
        L"if (Get-Command Set-WinUILanguageOverride -ErrorAction SilentlyContinue) { Set-WinUILanguageOverride -Language '" + target + L"' }; "
        L"if (Get-Command New-WinUserLanguageList -ErrorAction SilentlyContinue) { "
        L"$cur = Get-WinUserLanguageList; "
        L"$newList = New-WinUserLanguageList -Language '" + target + L"'; "
        L"foreach ($l in $cur) { if ($l.LanguageTag -ine '" + target + L"') { $newList.Add($l) } }; ";
    if (!opts.fallback_bcp47.empty() && _stricmp(opts.fallback_bcp47.c_str(), opts.target_bcp47.c_str()) != 0) {
        script += L"if (-not ($newList | Where-Object { $_.LanguageTag -ieq '" + fb + L"' })) { $newList.Add('" + fb + L"') }; ";
    }
    script += L"Set-WinUserLanguageList -LanguageList $newList -Force }; ";
    if (opts.set_system_locale) {
        script += L"if (Get-Command Set-WinSystemLocale -ErrorAction SilentlyContinue) { Set-WinSystemLocale -SystemLocale '" + target + L"' }; ";
    }
    if (opts.copy_to_welcome_screen || opts.copy_to_new_users) {
        script += L"if (Get-Command Set-SystemPreferredUILanguage -ErrorAction SilentlyContinue) { "
                  L"Set-SystemPreferredUILanguage -Language '" + target + L"' }; "
                  L"if (Get-Command Copy-UserInternationalSettingsToSystem -ErrorAction SilentlyContinue) { "
                  L"Copy-UserInternationalSettingsToSystem -WelcomeScreen $" +
                  std::wstring(opts.copy_to_welcome_screen ? L"true" : L"false") +
                  L" -NewUser $" + std::wstring(opts.copy_to_new_users ? L"true" : L"false") + L" }; ";
    }

    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" + script + L"\"";
    DWORD exit_code = 0;
    std::string out;
    bool ran = run_hidden_wait(cmd, 60000, exit_code, out);
    if (on_log) {
        on_log("INTL", ran ? ("Applied Win10/11 Set-WinUILanguageOverride & LanguageList (exit " + std::to_string(exit_code) + ").")
                           : "PowerShell international cmdlets unavailable; applied direct MUI/Locale registry keys.");
    }
    return ran && exit_code == 0;
}

std::string pick_best_cached_lxp(const std::filesystem::path& lxp_dir, uint32_t os_build) {
    std::error_code ec;
    if (!std::filesystem::exists(lxp_dir, ec)) return {};
    std::vector<Fe3DownloadFile> cands;
    for (const auto& entry : std::filesystem::directory_iterator(lxp_dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string ext = to_lower_ascii(entry.path().extension().string());
        if (ext == ".appx" || ext == ".msix" || ext == ".appxbundle" || ext == ".msixbundle") {
            Fe3DownloadFile f;
            f.url = entry.path().string();
            f.file_name = entry.path().filename().string();
            cands.push_back(std::move(f));
        }
    }
    if (cands.empty()) return {};
    auto best = select_best_lxp_download(cands, os_build);
    return best ? best->url : cands.front().url;
}

} // namespace

bool save_preflight_snapshot(const OsInfo& os,
                             const OfficeAudit& office,
                             std::string& snapshot_path_out,
                             std::string& error_out) {
    std::filesystem::path snap_dir = std::filesystem::path(get_cache_root_dir()).parent_path() / "Snapshots";
    std::error_code ec;
    std::filesystem::create_directories(snap_dir, ec);

    std::filesystem::path snap_file = snap_dir / ("snapshot_" + timestamp_slug() + ".json");
    std::ofstream ofs(snap_file, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        error_out = "Unable to write snapshot file: " + snap_file.string();
        return false;
    }

    ofs << "{\n"
        << "  \"os_product\": \"" << os.product_name << "\",\n"
        << "  \"os_edition\": \"" << os.edition_id << "\",\n"
        << "  \"os_build\": \"" << os.major << "." << os.minor << "." << os.build << "." << os.ubr << "\",\n"
        << "  \"single_language_lock\": " << (os.single_language_lock ? "true" : "false") << ",\n"
        << "  \"active_ui_lang\": \"" << os.active_ui_lang << "\",\n"
        << "  \"system_locale\": \"" << os.system_locale << "\",\n"
        << "  \"office_c2r_installed\": " << (office.c2r.installed ? "true" : "false") << ",\n"
        << "  \"office_version\": \"" << office.c2r.version << "\",\n"
        << "  \"office_culture\": \"" << office.c2r.client_culture << "\"\n"
        << "}\n";
    ofs.close();
    snapshot_path_out = snap_file.string();
    return true;
}

bool apply_atomic_intl_sync(const SyncOptions& opts,
                            const OsInfo& os,
                            const LogCallback& on_log,
                            std::string& error_out) {
    std::string kb_id;
    if (auto item = find_language_by_tag(opts.target_bcp47)) {
        kb_id = item->keyboard_id;
    }
    const std::string xml = build_intl_unattend_xml(opts, kb_id);

    std::filesystem::path snap_dir = std::filesystem::path(get_cache_root_dir()).parent_path() / "Snapshots";
    std::error_code ec;
    std::filesystem::create_directories(snap_dir, ec);
    std::filesystem::path xml_path = snap_dir / "last_intl.xml";
    {
        std::ofstream ofs(xml_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            error_out = "Cannot write intl.cpl XML: " + xml_path.string();
            return false;
        }
        ofs.write(xml.data(), static_cast<std::streamsize>(xml.size()));
    }

    if (on_log) on_log("INTL", "Applying atomic globalization sync via rundll32 intl.cpl,,/f:\"" + xml_path.string() + "\"");

    std::wstring cmd = L"rundll32.exe shell32.dll,Control_RunDLL intl.cpl,,/f:\"" + xml_path.wstring() + L"\"";
    DWORD exit_code = 0;
    std::string proc_out;
    bool rundll_ran = run_hidden_wait(cmd, 60000, exit_code, proc_out);

    // Always write consistent MUI, PreferredUILanguages, regional date/time & purge stale MuiCache
    apply_consistent_locale_and_mui_registry(opts.target_bcp47, opts.fallback_bcp47, os.is_elevated);

    bool ps_ok = false;
    if (os.family == OsFamily::Win10Pre1803 || os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11) {
        ps_ok = apply_win10_powershell_language_override(opts, on_log);
    }

    if (!rundll_ran && !ps_ok && !os.is_elevated) {
        error_out = "Failed to apply intl.cpl or PowerShell globalization settings";
        return false;
    }
    return true;
}

bool execute_full_language_switch(const SyncOptions& opts,
                                  const OsInfo& os,
                                  const OfficeAudit& office,
                                  std::atomic<bool>& cancel_flag,
                                  const ProgressCallback& on_progress,
                                  const LogCallback& on_log,
                                  std::string& error_out) {
    auto emit = [&](int pct, const std::string& stage, const std::string& msg) {
        if (on_progress) {
            ProgressEvent ev;
            ev.tag = "GLOBAL";
            ev.stage = stage;
            ev.percent = pct;
            ev.message = msg;
            on_progress(ev);
        }
        if (on_log) on_log(stage, msg);
    };

    // Step 1: Pre-flight snapshot
    emit(5, "SNAPSHOT", "Saving pre-flight rollback snapshot...");
    std::string snap_path;
    if (!save_preflight_snapshot(os, office, snap_path, error_out)) {
        return false;
    }
    if (on_log) on_log("SNAPSHOT", "Saved: " + snap_path);

    // Check if target language is already installed on Windows
    bool already_installed = (_stricmp(os.active_ui_lang.c_str(), opts.target_bcp47.c_str()) == 0);
    if (!already_installed) {
        for (const auto& inst : os.installed_ui_langs) {
            if (_stricmp(inst.c_str(), opts.target_bcp47.c_str()) == 0) {
                already_installed = true;
                break;
            }
        }
    }

    const std::filesystem::path cbs_dir = std::filesystem::path(get_cache_root_dir()) / "CBS" / opts.target_bcp47;
    const std::filesystem::path lxp_dir = std::filesystem::path(get_cache_root_dir()) / "LXP" / opts.target_bcp47;

    auto has_cached_cbs = [&]() {
        std::error_code ec;
        if (!std::filesystem::exists(cbs_dir, ec)) return false;
        for (const auto& e : std::filesystem::directory_iterator(cbs_dir, ec)) {
            if (e.is_regular_file() && to_lower_ascii(e.path().extension().string()) == ".cab") return true;
        }
        return false;
    };

    // Step 1.5: If target is neither installed nor cached locally, auto-download the single best build now!
    std::string best_lxp = pick_best_cached_lxp(lxp_dir, os.build);
    if (!already_installed && !has_cached_cbs() && best_lxp.empty()) {
        if (auto item = find_language_by_tag(opts.target_bcp47)) {
            emit(12, "HTTP", "Language pack not cached yet — downloading single best build for " + opts.target_bcp47 + "...");
            DownloadControl dl_ctrl;
            std::string cbs_path, cbs_err;
            download_cbs_lp_inline(*item, os, dl_ctrl, cbs_path, on_progress, on_log, cbs_err);
            if (opts.install_lxp && (os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11)) {
                std::vector<std::string> lxp_files;
                std::string lxp_err;
                if (!download_lxp_inline(*item, os, dl_ctrl, lxp_files, on_progress, on_log, lxp_err)) {
                    if (on_log) on_log("FE3", "Auto-download LXP note: " + lxp_err);
                }
            }
            best_lxp = pick_best_cached_lxp(lxp_dir, os.build);
        }
    }

    // Step 2: Open DISM session (non-fatal on stripped WinPE builds where DismApi.dll is absent)
    DismEngine dism;
    std::string dism_init_err;
    bool dism_ready = dism.initialize(dism_init_err) && dism.open_online_session(dism_init_err);
    if (!dism_ready && on_log) {
        on_log("DISM", "DismApi unavailable (" + dism_init_err + ") — will use Direct MUI Deploy fallback if needed.");
    }

    std::string old_lp_pkg;
    if (dism_ready) {
        std::string tmp_err;
        old_lp_pkg = dism.find_language_pack_package(os.active_ui_lang, tmp_err);
    }

    bool pack_installed_ok = already_installed;
    std::string last_install_err;

    // Install any cached CBS .cab for target language
    if (dism_ready && std::filesystem::exists(cbs_dir)) {
        for (const auto& entry : std::filesystem::directory_iterator(cbs_dir)) {
            if (to_lower_ascii(entry.path().extension().string()) == ".cab") {
                emit(25, "DISM", "Installing CBS language pack: " + entry.path().filename().string());
                std::string cerr;
                if (dism.add_package(entry.path().string(), &cancel_flag, on_progress, cerr)) {
                    pack_installed_ok = true;
                } else {
                    last_install_err = cerr;
                    if (on_log) on_log("DISM", "CBS install warning: " + cerr);
                }
            }
        }
    }

    // Install ONLY the single best matching LXP .appx/.msix on Win10 1803+ / Win11
    if (opts.install_lxp && (os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11)) {
        if (!best_lxp.empty()) {
            emit(40, "LXP", "Installing LXP package: " + std::filesystem::path(best_lxp).filename().string());
            std::string user_err, prov_err;
            bool user_ok = dism.register_user_lxp(best_lxp, on_log, user_err);
            if (!user_ok && on_log) on_log("LXP", "User registration note: " + user_err);

            bool prov_ok = dism.add_provisioned_lxp(best_lxp, "", on_log, prov_err);
            if (!prov_ok && on_log) on_log("LXP", "Machine provisioning note: " + prov_err);

            if (user_ok || prov_ok) {
                pack_installed_ok = true;
            } else {
                last_install_err = user_err + " | " + prov_err;
            }

            // WinPE / Live-USB / SYSTEM-account / Stripped OS automatic fallback:
            // Unpack the real Microsoft *.mui files directly from the LXP .appx into %SystemRoot%!
            if (!pack_installed_ok) {
                emit(50, "MUI", "Standard AppX/DISM unavailable — deploying official .mui files directly into Windows...");
                std::string direct_err;
                if (deploy_lxp_mui_direct(best_lxp, opts.target_bcp47, on_log, direct_err)) {
                    pack_installed_ok = true;
                } else {
                    last_install_err += " | DirectMUI: " + direct_err;
                }
            }
        }

        // Windows 11 22H2+ native Install-Language fallback if offline LXP did not succeed
        if (!pack_installed_ok && os.build >= 22621) {
            emit(56, "WIN11", "Falling back to Windows 11 Install-Language -Language " + opts.target_bcp47 + "...");
            std::string ps_err;
            if (dism.install_windows_language_ps(opts.target_bcp47, opts.copy_to_welcome_screen, on_log, ps_err)) {
                pack_installed_ok = true;
            } else {
                last_install_err = ps_err;
                if (on_log) on_log("WIN11", "Install-Language note: " + ps_err);
            }
        }
    }

    if (!pack_installed_ok) {
        if (dism_ready) dism.close_session();
        error_out = "No language pack could be installed for " + opts.target_bcp47 +
                    (last_install_err.empty() ? " (download failed or no package cached)" : (": " + last_install_err));
        return false;
    }

    // Add Basic typing FOD on Win10/11 when DISM is available
    if (dism_ready && opts.install_basic_fods && (os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11)) {
        const std::string basic_cap = "Language.Basic~~~" + opts.target_bcp47 + "~0.0.1.0";
        emit(64, "FOD", "Installing capability " + basic_cap + "...");
        std::string fod_err;
        if (!dism.add_capability(basic_cap, "", &cancel_flag, on_progress, fod_err)) {
            if (on_log) on_log("FOD", "Non-fatal FOD warning: " + fod_err);
        }
    }

    // Step 3: Atomic intl.cpl + consistent MUI/Locale registry + MuiCache purge + Win10/11 override
    emit(76, "INTL", "Syncing Display Language, Regional Format, Welcome Screen & clearing stale MuiCache...");
    if (!apply_atomic_intl_sync(opts, os, on_log, error_out)) {
        if (dism_ready) dism.close_session();
        return false;
    }

    // Step 4: Power-Safe Single Language Clean Swap — ONLY remove old LP after new LP + sync succeeded
    const bool must_remove_old = os.single_language_lock || opts.remove_old_language;
    if (dism_ready && must_remove_old && !old_lp_pkg.empty() &&
        _stricmp(os.active_ui_lang.c_str(), opts.target_bcp47.c_str()) != 0) {
        emit(86, "SWAP", "Single Language Clean Swap: removing previous pack " + old_lp_pkg);
        if (!dism.remove_package_by_name(old_lp_pkg, &cancel_flag, on_progress, error_out)) {
            dism.close_session();
            return false;
        }
    }

    if (dism_ready) dism.close_session();

    // Step 5: Optional Office C2R sync
    if (opts.sync_office_ui && office.c2r.installed) {
        if (auto item = find_language_by_tag(opts.target_bcp47)) {
            emit(92, "OFFICE", "Syncing Microsoft Office C2R for " + item->office_culture + "...");
            DownloadControl dl_ctrl;
            std::string cache_root;
            std::string off_err;
            if (download_office_language_inline(office.c2r, *item, opts.office_proofing_only, dl_ctrl, cache_root, on_progress, on_log, off_err)) {
                install_office_language_from_cache(office.c2r, cache_root, item->office_culture, opts.office_proofing_only, false, on_log, off_err);
            }
            if (!off_err.empty() && on_log) {
                on_log("OFFICE", "Non-fatal Office sync note: " + off_err);
            }
            set_office_language_preferences(item->office_culture, true, off_err);
        }
    }

    if (os.ubr > 0 && on_log) {
        on_log("TIP", "Host has cumulative updates (UBR=" + std::to_string(os.ubr) +
                      "). Run Windows Update once after reboot to localize recent security-update strings.");
    }

    emit(100, "DONE", "Language switch to " + opts.target_bcp47 + " complete! Refresh Explorer or reboot to activate.");
    return true;
}

} // namespace ls
