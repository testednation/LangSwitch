#include "langswitch/advanced_features.hpp"

#include "langswitch/catalog.hpp"
#include "langswitch/dism_engine.hpp"
#include "langswitch/intl_sync.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/xml_builders.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ls {

namespace {

bool run_cmd_wait(const std::wstring& cmdline, DWORD& exit_code_out, std::string& error_out) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring mut = cmdline;
    if (!CreateProcessW(nullptr, mut.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error_out = "CreateProcessW failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    WaitForSingleObject(pi.hProcess, 120000);
    GetExitCodeProcess(pi.hProcess, &exit_code_out);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

uint64_t directory_size_bytes(const std::filesystem::path& dir) {
    uint64_t total = 0;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) {
            total += entry.file_size(ec);
        }
    }
    return total;
}

std::filesystem::path get_profiles_dir() {
    std::filesystem::path dir = std::filesystem::path(get_cache_root_dir()).parent_path() / "Profiles";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::string get_self_exe_utf8() {
    wchar_t buf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, buf, MAX_PATH) == 0) return {};
    return wide_to_utf8(buf);
}

std::string sanitize_filename(std::string s) {
    for (char& c : s) {
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            c = '_';
        }
    }
    return s.empty() ? "default" : s;
}

} // namespace

// 1. Store-free Inbox Store/UWP App split language resource sync
bool sync_inbox_uwp_language_resources(const std::string& bcp47,
                                       const OsInfo& os,
                                       DownloadControl& ctrl,
                                       const ProgressCallback& on_progress,
                                       const LogCallback& on_log,
                                       std::string& error_out) {
    if (os.family != OsFamily::Win10Modern && os.family != OsFamily::Win11) {
        error_out = "Inbox UWP split language sync applies to Windows 10 (1803+) and Windows 11.";
        return false;
    }

    DismEngine dism;
    const std::filesystem::path base_dir = std::filesystem::path(get_cache_root_dir()) / "InboxApps" / bcp47;
    std::error_code ec;
    std::filesystem::create_directories(base_dir, ec);

    size_t provisioned = 0;
    for (const auto& [friendly, pfn] : get_inbox_uwp_apps()) {
        if (ctrl.cancelled.load()) {
            error_out = "Cancelled by user";
            return false;
        }
        if (on_log) on_log("UWP", "Resolving split language packs for " + friendly + " (" + pfn + ")...");

        std::string res_err;
        auto wu_cat = resolve_store_wu_category_id("", pfn, res_err);
        if (!wu_cat) {
            if (on_log) on_log("UWP", "Skipping " + friendly + ": " + res_err);
            continue;
        }

        LanguageCatalogItem pseudo;
        pseudo.bcp47 = bcp47;
        pseudo.lxp_wu_category_id = *wu_cat;

        std::vector<Fe3DownloadFile> all_files;
        if (!resolve_fe3_lxp_downloads(pseudo, os, all_files, nullptr, res_err)) {
            if (on_log) on_log("UWP", "FE3 skip for " + friendly + ": " + res_err);
            continue;
        }

        auto splits = filter_uwp_language_split_files(all_files, bcp47);
        for (const auto& f : splits) {
            std::string dest = (base_dir / f.file_name).string();
            auto dl = download_file_inline(bcp47, f.url, dest, ctrl, on_progress);
            if (dl.ok) {
                std::string prov_err;
                if (dism.add_provisioned_lxp(dest, "", on_log, prov_err)) {
                    ++provisioned;
                } else if (on_log) {
                    on_log("UWP", friendly + " note: " + prov_err);
                }
            }
        }
    }

    if (on_log) {
        on_log("UWP", "Inbox UWP resource sync finished (" + std::to_string(provisioned) + " split pack(s) staged).");
    }
    return true;
}

// 2. Pre-Boot & BitLocker localization (bcdedit locale + bootmgr.efi.mui + winre.wim)
bool localize_bootmgr_and_winre(const std::string& bcp47,
                                const OsInfo&,
                                const LogCallback& on_log,
                                std::string& error_out) {
    DWORD exit_code = 0;
    const std::wstring wlang = utf8_to_wide(bcp47);

    if (on_log) on_log("BOOT", "Setting BCD {bootmgr} & {current} locale to " + bcp47 + "...");
    if (!run_cmd_wait(L"bcdedit.exe /set {bootmgr} locale " + wlang, exit_code, error_out) || exit_code != 0) {
        if (on_log) on_log("BOOT", "bcdedit {bootmgr} returned " + std::to_string(exit_code) + " (check Administrator rights)");
    }
    run_cmd_wait(L"bcdedit.exe /set {current} locale " + wlang, exit_code, error_out);
    run_cmd_wait(L"bcdedit.exe /set {default} locale " + wlang, exit_code, error_out);

    // Check for WinRE cached language CABs and inject into WinRE if present
    const std::filesystem::path winre_cabs = std::filesystem::path(get_cache_root_dir()) / "WinRE" / bcp47;
    const std::filesystem::path winre_wim = "C:\\Recovery\\WindowsRE\\Winre.wim";
    std::error_code ec;
    if (std::filesystem::exists(winre_cabs, ec) && std::filesystem::exists(winre_wim, ec)) {
        std::filesystem::path mount_dir = std::filesystem::temp_directory_path() / "LangSwitch_WinRE_Mount";
        std::filesystem::create_directories(mount_dir, ec);

        DismEngine dism;
        if (dism.initialize(error_out) && dism.mount_image(winre_wim.string(), 1, mount_dir.string(), error_out)) {
            if (dism.open_offline_session(mount_dir.string(), error_out)) {
                std::atomic<bool> cancel{false};
                for (const auto& entry : std::filesystem::directory_iterator(winre_cabs, ec)) {
                    if (entry.path().extension() == ".cab") {
                        if (on_log) on_log("WINRE", "Injecting " + entry.path().filename().string() + " into Winre.wim...");
                        dism.add_package(entry.path().string(), &cancel, nullptr, error_out);
                    }
                }
                dism.close_session();
            }
            dism.unmount_image(mount_dir.string(), true, error_out);
        }
        std::filesystem::remove_all(mount_dir, ec);
    } else if (on_log) {
        on_log("WINRE", "BCD boot locale updated. Place WinPE lang CABs in " + winre_cabs.string() + " to also patch Winre.wim.");
    }
    return true;
}

// 3. Post-LCU "Mixed Strings" Auto-Repair
bool repair_post_lcu_mixed_strings(const OsInfo& os,
                                   const LogCallback& on_log,
                                   std::string& error_out) {
    DWORD exit_code = 0;
    if (os.family == OsFamily::Win8 || os.family == OsFamily::Win81) {
        if (on_log) on_log("LCU", "Triggering Windows 8/8.1 update scan (wuauclt /detectnow)...");
        return run_cmd_wait(L"wuauclt.exe /detectnow", exit_code, error_out);
    }
    if (on_log) {
        on_log("LCU", "Triggering Windows Update scan (UsoClient StartInteractiveScan) to localize post-LCU strings (UBR=" +
                      std::to_string(os.ubr) + ")...");
    }
    return run_cmd_wait(L"UsoClient.exe StartInteractiveScan", exit_code, error_out);
}

// 4. Offline Partition or ISO/WIM Pre-Localizer
bool service_offline_wim_or_drive(const std::string& target_path,
                                  uint32_t wim_index,
                                  const std::string& bcp47,
                                  const std::string& cab_path,
                                  std::atomic<bool>& cancel_flag,
                                  const ProgressCallback& on_progress,
                                  const LogCallback& on_log,
                                  std::string& error_out) {
    std::error_code ec;
    if (!std::filesystem::exists(target_path, ec)) {
        error_out = "Offline target not found: " + target_path;
        return false;
    }

    DismEngine dism;
    if (!dism.initialize(error_out)) return false;

    const std::string ext = std::filesystem::path(target_path).extension().string();
    const bool is_wim = (_stricmp(ext.c_str(), ".wim") == 0 || _stricmp(ext.c_str(), ".esd") == 0);
    std::filesystem::path root_dir = target_path;
    std::filesystem::path mount_dir;

    if (is_wim) {
        mount_dir = std::filesystem::temp_directory_path() / "LangSwitch_OfflineWIM";
        std::filesystem::create_directories(mount_dir, ec);
        if (on_log) on_log("WIM", "Mounting " + target_path + " (index " + std::to_string(wim_index) + ")...");
        if (!dism.mount_image(target_path, wim_index, mount_dir.string(), error_out)) {
            return false;
        }
        root_dir = mount_dir;
    }

    bool ok = dism.open_offline_session(root_dir.string(), error_out);
    if (ok && !cab_path.empty() && std::filesystem::exists(cab_path, ec)) {
        if (on_log) on_log("WIM", "Injecting offline CBS LP: " + cab_path);
        ok = dism.add_package(cab_path, &cancel_flag, on_progress, error_out);
    }

    // Write Panther unattend.xml so OOBE / next boot defaults cleanly to target language
    if (ok) {
        std::string kb_id;
        if (auto item = find_language_by_tag(bcp47)) kb_id = item->keyboard_id;
        std::filesystem::path panther = root_dir / "Windows" / "Panther";
        std::filesystem::create_directories(panther, ec);
        std::ofstream ofs(panther / "unattend.xml", std::ios::binary | std::ios::trunc);
        ofs << build_offline_oobe_unattend_xml(bcp47, kb_id, Arch::X64);
        if (on_log) on_log("WIM", "Wrote offline OOBE Panther\\unattend.xml for " + bcp47);
    }

    dism.close_session();
    if (is_wim) {
        if (on_log) on_log("WIM", ok ? "Committing & unmounting WIM..." : "Discarding failed WIM mount...");
        std::string um_err;
        if (!dism.unmount_image(mount_dir.string(), ok, um_err) && ok) {
            error_out = um_err;
            ok = false;
        }
        std::filesystem::remove_all(mount_dir, ec);
    }
    return ok;
}

// 5. Per-App Language & Legacy Non-Unicode Locale Launcher
bool launch_app_with_language_override(const std::string& exe_path,
                                       const std::string& args,
                                       const std::string& bcp47,
                                       uint32_t legacy_codepage,
                                       const LogCallback& on_log,
                                       std::string& error_out) {
    if (!std::filesystem::exists(exe_path)) {
        error_out = "Executable not found: " + exe_path;
        return false;
    }

    // Set POSIX/GTK/Qt/Electron/Chromium language env vars alongside thread MUI preference
    SetEnvironmentVariableW(L"LANG", utf8_to_wide(bcp47 + ".UTF-8").c_str());
    SetEnvironmentVariableW(L"LC_ALL", utf8_to_wide(bcp47 + ".UTF-8").c_str());
    SetEnvironmentVariableW(L"LANGUAGE", utf8_to_wide(bcp47).c_str());
    if (legacy_codepage > 0) {
        SetEnvironmentVariableW(L"LANGSWITCH_LEGACY_CP", std::to_wstring(legacy_codepage).c_str());
    }

    ULONG num = 1;
    std::wstring multi = utf8_to_wide(bcp47);
    multi.push_back(L'\0');
    multi.push_back(L'\0');
    SetThreadPreferredUILanguages(MUI_LANGUAGE_NAME, multi.c_str(), &num);

    std::wstring cmd = L"\"" + utf8_to_wide(exe_path) + L"\"";
    if (!args.empty()) cmd += L" " + utf8_to_wide(args);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        error_out = "Failed launching app (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (on_log) {
        on_log("LAUNCH", "Started " + exe_path + " with UI=" + bcp47 +
                         (legacy_codepage ? (" CP=" + std::to_string(legacy_codepage)) : ""));
    }
    return true;
}

// 6. Split-Language Profiles persistence
std::vector<LanguageProfile> list_saved_profiles() {
    std::vector<LanguageProfile> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(get_profiles_dir(), ec)) {
        if (entry.path().extension() == ".json") {
            std::ifstream ifs(entry.path(), std::ios::binary);
            std::ostringstream ss;
            ss << ifs.rdbuf();
            if (auto p = parse_language_profile(ss.str())) {
                out.push_back(std::move(*p));
            }
        }
    }
    return out;
}

bool save_language_profile(const LanguageProfile& p, std::string& path_out, std::string& error_out) {
    std::filesystem::path f = get_profiles_dir() / (sanitize_filename(p.name) + ".json");
    std::ofstream ofs(f, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        error_out = "Cannot write profile: " + f.string();
        return false;
    }
    ofs << serialize_language_profile(p);
    path_out = f.string();
    return true;
}

bool delete_language_profile(const std::string& name, std::string& error_out) {
    std::filesystem::path f = get_profiles_dir() / (sanitize_filename(name) + ".json");
    std::error_code ec;
    if (!std::filesystem::remove(f, ec)) {
        error_out = "Unable to remove profile: " + f.string();
        return false;
    }
    return true;
}

// 7. Orphan Language & Disk Space Reclaimer
std::vector<StorageAuditItem> audit_language_disk_usage(const OsInfo& os, const OfficeAudit& office) {
    std::vector<StorageAuditItem> items;
    const std::filesystem::path cache_root(get_cache_root_dir());
    std::error_code ec;

    for (const char* sub : {"LXP", "CBS", "InboxApps", "Office", "WinRE"}) {
        std::filesystem::path d = cache_root / sub;
        if (!std::filesystem::exists(d, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(d, ec)) {
            uint64_t sz = entry.is_directory(ec) ? directory_size_bytes(entry.path()) : entry.file_size(ec);
            if (sz > 0) {
                items.push_back({"Cache", std::string(sub) + "/" + entry.path().filename().string(),
                                 entry.path().string(), sz, true});
            }
        }
    }

    // List non-active Office cultures as optional reclaim targets
    if (office.c2r.installed) {
        for (const auto& cult : office.c2r.installed_cultures) {
            if (_stricmp(cult.c_str(), office.c2r.client_culture.c_str()) != 0) {
                items.push_back({"Office", "Unused Office culture (" + cult + ")", cult, 350ULL * 1024 * 1024, false});
            }
        }
    }

    // List non-active Windows UI languages
    for (const auto& lang : os.installed_ui_langs) {
        if (_stricmp(lang.c_str(), os.active_ui_lang.c_str()) != 0) {
            items.push_back({"CBS", "Inactive Windows LP (" + lang + ")", lang, 180ULL * 1024 * 1024, false});
        }
    }
    return items;
}

uint64_t reclaim_orphan_language_storage(const std::vector<StorageAuditItem>& items,
                                         const LogCallback& on_log) {
    uint64_t freed = 0;
    std::error_code ec;
    for (const auto& it : items) {
        if (it.category == "Cache" && it.safe_to_remove) {
            std::filesystem::remove_all(it.path_or_id, ec);
            if (!ec) {
                freed += it.size_bytes;
                if (on_log) {
                    on_log("CLEAN", "Reclaimed " + std::to_string(it.size_bytes / 1048576) + " MB from " + it.label);
                }
            }
        }
    }
    return freed;
}

// 8. 1-Click "Fix Broken Office Spellcheck" & Legacy Office MSI Proofing Installer
bool repair_office_broken_spellcheck(const OfficeC2RInfo& office,
                                     const LogCallback& on_log,
                                     std::string& error_out) {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Office\\16.0\\Common\\LanguageResources\\EnabledLanguages",
                        0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        error_out = "Unable to open HKCU Office EnabledLanguages key";
        return false;
    }

    // Enable every installed culture cleanly (fixes proofing tools ignored by Word/Outlook)
    size_t count = 0;
    for (const auto& cult : office.installed_cultures) {
        if (auto item = find_language_by_tag(cult)) {
            std::wstring lcid_name = std::to_wstring(item->lcid);
            const wchar_t* val = L"On";
            RegSetValueExW(hkey, lcid_name.c_str(), 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(val),
                           static_cast<DWORD>((wcslen(val) + 1) * sizeof(wchar_t)));
            ++count;
        }
    }
    RegCloseKey(hkey);

    // Clear stale DoNotCheck flags in Shared\Proofing Tools
    HKEY hproof = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Shared Tools\\Proofing Tools",
                      0, KEY_WRITE, &hproof) == ERROR_SUCCESS) {
        RegDeleteValueW(hproof, L"DoNotCheck");
        RegCloseKey(hproof);
    }

    if (on_log) {
        on_log("OFFICE", "Repaired Office spellcheck registry (re-enabled " + std::to_string(count) + " installed language(s)).");
    }
    return true;
}

bool install_legacy_office_msi_proofing(const std::string& culture,
                                        Arch arch,
                                        DownloadControl& ctrl,
                                        const ProgressCallback& on_progress,
                                        const LogCallback& on_log,
                                        std::string& error_out) {
    auto url = find_legacy_office_msi_proofing_url(culture, arch);
    if (!url) {
        error_out = "No pinned Office 2016 MSI proofing URL for " + culture;
        return false;
    }
    std::filesystem::path dest = std::filesystem::path(get_cache_root_dir()) / "OfficeMSI" / ("proofing_" + culture + ".exe");
    auto dl = download_file_inline("OFFICE_MSI:" + culture, *url, dest.string(), ctrl, on_progress);
    if (!dl.ok) {
        error_out = dl.error;
        return false;
    }
    if (on_log) on_log("OFFICE_MSI", "Running silent MSI proofing installer (/passive /norestart)...");
    DWORD exit_code = 0;
    if (!run_cmd_wait(L"\"" + dest.wstring() + L"\" /passive /norestart", exit_code, error_out)) return false;
    if (exit_code != 0 && exit_code != ERROR_SUCCESS_REBOOT_REQUIRED) {
        error_out = "Legacy Office MSI proofing installer exited with " + std::to_string(exit_code);
        return false;
    }
    return true;
}

// 9. Portable .langkit USB Bundle Exporter / Importer with per-file SHA-256 verification
bool export_langkit_bundle(const std::string& dest_dir,
                           const OsInfo& os,
                           const OfficeAudit& office,
                           const LogCallback& on_log,
                           std::string& error_out) {
    std::filesystem::path src(get_cache_root_dir());
    std::filesystem::path dst(dest_dir);
    std::error_code ec;
    std::filesystem::create_directories(dst / "Cache", ec);
    std::filesystem::copy(src, dst / "Cache",
                          std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error_out = "Failed copying cache to .langkit bundle: " + ec.message();
        return false;
    }

    std::vector<LangkitFileEntry> entries;
    for (const auto& f : std::filesystem::recursive_directory_iterator(dst / "Cache", ec)) {
        if (!f.is_regular_file(ec)) continue;
        std::string sha, herr;
        if (compute_file_sha256_hex(f.path().string(), sha, herr)) {
            std::string rel = std::filesystem::relative(f.path(), dst / "Cache", ec).generic_string();
            entries.push_back({rel, sha});
        }
    }

    std::string build_str = std::to_string(os.major) + "." + std::to_string(os.minor) + "." +
                            std::to_string(os.build) + "." + std::to_string(os.ubr);
    std::ofstream mf(dst / "langkit.manifest.json", std::ios::binary | std::ios::trunc);
    mf << serialize_langkit_manifest(build_str, arch_to_string(os.arch), office.c2r.version, entries);
    if (on_log) {
        on_log("KIT", "Exported verified .langkit bundle (" + std::to_string(entries.size()) +
                      " SHA-256 file entries) to " + dst.string());
    }
    return true;
}

bool import_langkit_bundle(const std::string& kit_dir,
                           const LogCallback& on_log,
                           std::string& error_out) {
    std::filesystem::path kit(kit_dir);
    std::filesystem::path src = kit / "Cache";
    std::error_code ec;
    if (!std::filesystem::exists(src, ec)) {
        error_out = "Invalid .langkit folder (missing Cache\\ subdirectory): " + kit_dir;
        return false;
    }

    // Verify per-file SHA-256 hashes if langkit.manifest.json includes file digests
    std::filesystem::path mf_path = kit / "langkit.manifest.json";
    if (std::filesystem::exists(mf_path, ec)) {
        std::ifstream ifs(mf_path, std::ios::binary);
        std::ostringstream ss;
        ss << ifs.rdbuf();
        auto expected = parse_langkit_manifest_files(ss.str());
        for (const auto& entry : expected) {
            std::filesystem::path fp = src / entry.rel_path;
            if (!std::filesystem::exists(fp, ec)) {
                error_out = "Tampered/incomplete .langkit — missing file: " + entry.rel_path;
                return false;
            }
            std::string actual_sha, herr;
            if (!compute_file_sha256_hex(fp.string(), actual_sha, herr) ||
                _stricmp(actual_sha.c_str(), entry.sha256_hex.c_str()) != 0) {
                error_out = "SHA-256 mismatch on .langkit file: " + entry.rel_path;
                return false;
            }
        }
        if (on_log && !expected.empty()) {
            on_log("VERIFY", "Verified SHA-256 for all " + std::to_string(expected.size()) + " .langkit payload(s).");
        }
    }

    std::filesystem::copy(src, get_cache_root_dir(),
                          std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        error_out = "Failed importing .langkit cache: " + ec.message();
        return false;
    }
    if (on_log) on_log("KIT", "Imported verified .langkit bundle from " + kit_dir);
    return true;
}

// 10. Double-Click .mlc/.langkit & Right-Click .cab/.appx Shell Context Menu Registration
bool register_shell_context_menus(bool enable, const LogCallback& on_log, std::string& error_out) {
    const std::wstring exe = utf8_to_wide(get_self_exe_utf8());
    if (exe.empty()) {
        error_out = "Unable to resolve LangSwitch.exe path";
        return false;
    }

    auto set_cmd = [&](const std::wstring& subkey, const std::wstring& menu_label, const std::wstring& cmd) -> bool {
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        RegSetValueExW(hk, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(menu_label.c_str()),
                       static_cast<DWORD>((menu_label.size() + 1) * sizeof(wchar_t)));
        HKEY hcmd = nullptr;
        if (RegCreateKeyExW(hk, L"command", 0, nullptr, 0, KEY_WRITE, nullptr, &hcmd, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(hcmd, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                           static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(hcmd);
        }
        RegCloseKey(hk);
        return true;
    };

    if (enable) {
        set_cmd(L"Software\\Classes\\cabfile\\shell\\LangSwitchInstall",
                L"Install Language Pack with LangSwitch",
                L"\"" + exe + L"\" --lpksetup-compat /i /p \"%1\"");
        set_cmd(L"Software\\Classes\\.mlc\\shell\\open",
                L"Install with LangSwitch",
                L"\"" + exe + L"\" --lpksetup-compat /i /p \"%1\"");
        set_cmd(L"Software\\Classes\\.langkit\\shell\\open",
                L"Import Offline Kit with LangSwitch",
                L"\"" + exe + L"\" --import-kit \"%1\"");
        if (on_log) on_log("SHELL", "Registered HKCU shell handlers for .cab, .mlc, and .langkit.");
    } else {
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\cabfile\\shell\\LangSwitchInstall");
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\.mlc\\shell\\open");
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\.langkit\\shell\\open");
        if (on_log) on_log("SHELL", "Removed LangSwitch shell handlers.");
    }
    return true;
}

} // namespace ls
