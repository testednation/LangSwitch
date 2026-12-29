#include "langswitch/intl_sync.hpp"

#include "langswitch/catalog.hpp"
#include "langswitch/dism_engine.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/xml_builders.hpp"

#include <windows.h>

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

bool update_win10_user_profile_language_list(const std::string& target_bcp47, const std::string& fallback_bcp47) {
    // Windows 10/11 Settings & UWP apps read HKCU\Control Panel\International\User Profile\Languages (REG_MULTI_SZ)
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Control Panel\\International\\User Profile",
                        0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    std::wstring multi = utf8_to_wide(target_bcp47);
    multi.push_back(L'\0');
    if (!fallback_bcp47.empty() && _stricmp(fallback_bcp47.c_str(), target_bcp47.c_str()) != 0) {
        multi += utf8_to_wide(fallback_bcp47);
        multi.push_back(L'\0');
    }
    multi.push_back(L'\0');

    LONG r = RegSetValueExW(hkey, L"Languages", 0, REG_MULTI_SZ,
                            reinterpret_cast<const BYTE*>(multi.data()),
                            static_cast<DWORD>(multi.size() * sizeof(wchar_t)));
    RegCloseKey(hkey);
    return r == ERROR_SUCCESS;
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

    std::filesystem::path xml_path = std::filesystem::temp_directory_path() / ("langswitch_intl_" + timestamp_slug() + ".xml");
    {
        std::ofstream ofs(xml_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            error_out = "Cannot write temporary intl.cpl XML: " + xml_path.string();
            return false;
        }
        ofs.write(xml.data(), static_cast<std::streamsize>(xml.size()));
    }

    if (on_log) on_log("INTL", "Applying atomic globalization sync via control.exe intl.cpl,,/f:\"" + xml_path.string() + "\"");

    std::wstring cmd = L"control.exe intl.cpl,,/f:\"" + xml_path.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error_out = "Failed to launch control.exe intl.cpl (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::error_code ec;
    std::filesystem::remove(xml_path, ec);

    if (os.family == OsFamily::Win10Pre1803 || os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11) {
        update_win10_user_profile_language_list(opts.target_bcp47, opts.fallback_bcp47);
    }

    if (exit_code != 0) {
        error_out = "intl.cpl returned exit code " + std::to_string(exit_code);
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

    // Step 2: Open DISM session & install cached CBS LP / LXP / FODs
    DismEngine dism;
    if (!dism.initialize(error_out) || !dism.open_online_session(error_out)) {
        return false;
    }

    const std::string old_lp_pkg = dism.find_language_pack_package(os.active_ui_lang, error_out);

    // Install any cached CBS .cab for target language
    const std::filesystem::path cbs_dir = std::filesystem::path(get_cache_root_dir()) / "CBS" / opts.target_bcp47;
    if (std::filesystem::exists(cbs_dir)) {
        for (const auto& entry : std::filesystem::directory_iterator(cbs_dir)) {
            if (entry.path().extension() == ".cab") {
                emit(22, "DISM", "Installing CBS language pack: " + entry.path().filename().string());
                if (!dism.add_package(entry.path().string(), &cancel_flag, on_progress, error_out)) {
                    return false;
                }
            }
        }
    }

    // Install cached Store-free LXP .appx/.msix on Win10 1803+ / Win11
    if (opts.install_lxp && (os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11)) {
        const std::filesystem::path lxp_dir = std::filesystem::path(get_cache_root_dir()) / "LXP" / opts.target_bcp47;
        if (std::filesystem::exists(lxp_dir)) {
            for (const auto& entry : std::filesystem::directory_iterator(lxp_dir)) {
                auto ext = entry.path().extension().string();
                if (ext == ".appx" || ext == ".msix" || ext == ".appxbundle" || ext == ".msixbundle") {
                    emit(45, "LXP", "Provisioning Store-free LXP: " + entry.path().filename().string());
                    if (!dism.add_provisioned_lxp(entry.path().string(), "", on_log, error_out)) {
                        return false;
                    }
                }
            }
        }
    }

    // Add Basic typing FOD on Win10/11
    if (opts.install_basic_fods && (os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11)) {
        const std::string basic_cap = "Language.Basic~~~" + opts.target_bcp47 + "~0.0.1.0";
        emit(60, "FOD", "Installing capability " + basic_cap + "...");
        std::string fod_err;
        if (!dism.add_capability(basic_cap, "", &cancel_flag, on_progress, fod_err)) {
            if (on_log) on_log("FOD", "Non-fatal FOD warning: " + fod_err);
        }
    }

    // Step 3: Atomic intl.cpl sync (User + Welcome Screen + New Users + System Locale)
    emit(74, "INTL", "Syncing Display Language, Welcome Screen, New Users & System Locale...");
    if (!apply_atomic_intl_sync(opts, os, on_log, error_out)) {
        return false;
    }

    // Step 4: Power-Safe Single Language Clean Swap — ONLY remove old LP after new LP + sync succeeded
    const bool must_remove_old = os.single_language_lock || opts.remove_old_language;
    if (must_remove_old && !old_lp_pkg.empty() &&
        _stricmp(os.active_ui_lang.c_str(), opts.target_bcp47.c_str()) != 0) {
        emit(84, "SWAP", "Single Language Clean Swap: removing previous pack " + old_lp_pkg);
        if (!dism.remove_package_by_name(old_lp_pkg, &cancel_flag, on_progress, error_out)) {
            return false;
        }
    }

    dism.close_session();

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

    emit(100, "DONE", "Language switch to " + opts.target_bcp47 + " complete. Single reboot required.");
    return true;
}

} // namespace ls
