#include "langswitch/sys_replace.hpp"

#include "langswitch/catalog.hpp"
#include "langswitch/dism_engine.hpp"
#include "langswitch/intl_sync.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace ls {

namespace {

constexpr const wchar_t* kIfeoSubkey =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\lpksetup.exe";

std::string get_system_lpksetup_path() {
    wchar_t sysdir[MAX_PATH]{};
    if (GetSystemDirectoryW(sysdir, MAX_PATH) == 0) {
        return "C:\\Windows\\System32\\lpksetup.exe";
    }
    return (std::filesystem::path(sysdir) / "lpksetup.exe").string();
}

std::filesystem::path get_backup_dir() {
    std::filesystem::path dir = std::filesystem::path(get_cache_root_dir()).parent_path() / "Backups";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::filesystem::path get_stable_bin_path() {
    std::filesystem::path dir = std::filesystem::path(get_cache_root_dir()).parent_path() / "bin";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / "LangSwitch.exe";
}

std::string get_self_exe_path() {
    wchar_t buf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, buf, MAX_PATH) == 0) return {};
    return wide_to_utf8(buf);
}

bool enable_privilege(const wchar_t* priv_name) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, priv_name, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = (AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE) &&
             (GetLastError() == ERROR_SUCCESS);
    }
    CloseHandle(token);
    return ok;
}

// Grants BUILTIN\Administrators ownership and Full Control on a protected System32 file
// (e.g. TrustedInstaller-owned lpksetup.exe) so it can be safely backed up and replaced/restored.
bool take_ownership_and_grant_admin(const std::wstring& file_path, std::string& error_out) {
    enable_privilege(SE_TAKE_OWNERSHIP_NAME);
    enable_privilege(SE_BACKUP_NAME);
    enable_privilege(SE_RESTORE_NAME);
    enable_privilege(SE_SECURITY_NAME);

    PSID admin_sid = nullptr;
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    if (!AllocateAndInitializeSid(&nt_auth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                  DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &admin_sid)) {
        error_out = "AllocateAndInitializeSid failed";
        return false;
    }

    DWORD res = SetNamedSecurityInfoW(
        const_cast<LPWSTR>(file_path.c_str()),
        SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION,
        admin_sid, nullptr, nullptr, nullptr);
    if (res != ERROR_SUCCESS) {
        FreeSid(admin_sid);
        error_out = "SetNamedSecurityInfoW(OWNER) failed (error " + std::to_string(res) +
                    "). Ensure LangSwitch is running as Administrator.";
        return false;
    }

    EXPLICIT_ACCESSW ea{};
    ea.grfAccessPermissions = GENERIC_ALL;
    ea.grfAccessMode = SET_ACCESS;
    ea.grfInheritance = NO_INHERITANCE;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_GROUP;
    ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(admin_sid);

    PACL old_dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    GetNamedSecurityInfoW(file_path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                          nullptr, nullptr, &old_dacl, nullptr, &sd);

    PACL new_dacl = nullptr;
    res = SetEntriesInAclW(1, &ea, old_dacl, &new_dacl);
    if (res == ERROR_SUCCESS && new_dacl) {
        res = SetNamedSecurityInfoW(
            const_cast<LPWSTR>(file_path.c_str()),
            SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION,
            nullptr, nullptr, new_dacl, nullptr);
        LocalFree(new_dacl);
    }
    if (sd) LocalFree(sd);
    FreeSid(admin_sid);

    if (res != ERROR_SUCCESS) {
        error_out = "SetNamedSecurityInfoW(DACL) failed (error " + std::to_string(res) + ")";
        return false;
    }
    return true;
}

} // namespace

SystemIntegrationStatus inspect_system_integration() {
    SystemIntegrationStatus st;
    st.system_lpksetup_path = get_system_lpksetup_path();

    // 1. Check IFEO Debugger hook
    DWORD size = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kIfeoSubkey, L"Debugger",
                     RRF_RT_REG_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS && size > 0) {
        std::wstring buf(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_LOCAL_MACHINE, kIfeoSubkey, L"Debugger",
                         RRF_RT_REG_SZ, nullptr, buf.data(), &size) == ERROR_SUCCESS) {
            while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
            st.ifeo_target = wide_to_utf8(buf);
            st.ifeo_active = (st.ifeo_target.find("LangSwitch") != std::string::npos);
        }
    }

    // 2. Check Direct System File backup & SHA-256 comparison
    std::filesystem::path bak = get_backup_dir() / "lpksetup.exe.orig";
    st.backup_path = bak.string();
    std::error_code ec;
    if (std::filesystem::exists(bak, ec)) {
        st.backup_exists = true;
        std::string err;
        compute_file_sha256_hex(bak.string(), st.backup_sha256, err);

        std::string sys_hash, self_hash;
        if (compute_file_sha256_hex(st.system_lpksetup_path, sys_hash, err) &&
            compute_file_sha256_hex(get_self_exe_path(), self_hash, err)) {
            st.direct_replaced = (!sys_hash.empty() && sys_hash == self_hash);
            if (!st.direct_replaced && !st.ifeo_active && !sys_hash.empty()) {
                st.overwritten_by_wu = true;
            }
        }
    }

    return st;
}

bool install_lpksetup_replacement(SystemReplaceMode mode,
                                  const LogCallback& on_log,
                                  std::string& error_out) {
    if (mode == SystemReplaceMode::None) {
        return restore_original_system_files(on_log, error_out);
    }

    const std::string self_exe = get_self_exe_path();
    if (self_exe.empty()) {
        error_out = "Unable to resolve current LangSwitch.exe path";
        return false;
    }

    if (mode == SystemReplaceMode::IfeoHook) {
        // Copy LangSwitch.exe to a stable ProgramData location so moving/deleting Downloads copy never breaks lpksetup
        std::filesystem::path stable_exe = get_stable_bin_path();
        std::error_code ec;
        if (_stricmp(self_exe.c_str(), stable_exe.string().c_str()) != 0) {
            std::filesystem::copy_file(self_exe, stable_exe, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                error_out = "Failed staging stable LangSwitch binary: " + ec.message();
                return false;
            }
        }

        HKEY hkey = nullptr;
        LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kIfeoSubkey, 0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr);
        if (r != ERROR_SUCCESS) {
            error_out = "Failed creating IFEO registry key (error " + std::to_string(r) +
                        "). Run LangSwitch as Administrator.";
            return false;
        }
        std::wstring dbg_val = L"\"" + stable_exe.wstring() + L"\" --lpksetup-compat";
        r = RegSetValueExW(hkey, L"Debugger", 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(dbg_val.c_str()),
                           static_cast<DWORD>((dbg_val.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hkey);
        if (r != ERROR_SUCCESS) {
            error_out = "Failed setting IFEO Debugger value (error " + std::to_string(r) + ")";
            return false;
        }
        if (on_log) {
            on_log("SYS", "Enabled SFC-safe IFEO interception: lpksetup.exe -> " + stable_exe.string());
        }
        return true;
    }

    if (mode == SystemReplaceMode::DirectFileReplace) {
        const std::string sys_lpk = get_system_lpksetup_path();
        const std::wstring w_sys_lpk = utf8_to_wide(sys_lpk);
        const std::filesystem::path bak = get_backup_dir() / "lpksetup.exe.orig";

        std::error_code ec;
        if (!std::filesystem::exists(sys_lpk, ec)) {
            error_out = "System file not found: " + sys_lpk;
            return false;
        }

        // Preserve unmodified original Microsoft lpksetup.exe (never overwrite an existing .orig backup!)
        if (!std::filesystem::exists(bak, ec)) {
            std::filesystem::copy_file(sys_lpk, bak, ec);
            if (ec) {
                error_out = "Failed backing up original lpksetup.exe: " + ec.message();
                return false;
            }
            std::string orig_sha, hash_err;
            compute_file_sha256_hex(bak.string(), orig_sha, hash_err);
            std::ofstream mf(get_backup_dir() / "backup_manifest.json", std::ios::binary | std::ios::trunc);
            mf << "{\n  \"original_path\": \"" << sys_lpk << "\",\n  \"sha256\": \"" << orig_sha << "\"\n}\n";
            if (on_log) on_log("BACKUP", "Saved original lpksetup.exe -> " + bak.string() + " (SHA-256=" + orig_sha.substr(0, 16) + "...)");
        }

        if (!take_ownership_and_grant_admin(w_sys_lpk, error_out)) {
            return false;
        }

        // Atomically move original aside and copy LangSwitch.exe into System32\lpksetup.exe
        std::wstring swap_path = w_sys_lpk + L".langswitch_old";
        DeleteFileW(swap_path.c_str());
        if (!MoveFileExW(w_sys_lpk.c_str(), swap_path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            error_out = "MoveFileExW failed (" + std::to_string(GetLastError()) +
                        "). Close any running lpksetup.exe instances and retry.";
            return false;
        }

        if (!CopyFileW(utf8_to_wide(self_exe).c_str(), w_sys_lpk.c_str(), FALSE)) {
            DWORD err = GetLastError();
            // Roll back swap immediately on copy failure
            MoveFileExW(swap_path.c_str(), w_sys_lpk.c_str(), MOVEFILE_REPLACE_EXISTING);
            error_out = "CopyFileW to System32\\lpksetup.exe failed (" + std::to_string(err) + ")";
            return false;
        }

        if (!DeleteFileW(swap_path.c_str())) {
            MoveFileExW(swap_path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }

        if (on_log) {
            on_log("SYS", "Replaced " + sys_lpk + " with LangSwitch. Original backed up at " + bak.string());
        }
        return true;
    }

    error_out = "Unsupported SystemReplaceMode";
    return false;
}

bool restore_original_system_files(const LogCallback& on_log, std::string& error_out) {
    bool did_anything = false;

    // 1. Remove IFEO Debugger hook if present
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoSubkey, 0, KEY_WRITE, &hkey) == ERROR_SUCCESS) {
        if (RegDeleteValueW(hkey, L"Debugger") == ERROR_SUCCESS) {
            did_anything = true;
            if (on_log) on_log("RESTORE", "Removed IFEO Debugger hook for lpksetup.exe.");
        }
        RegCloseKey(hkey);
        RegDeleteKeyW(HKEY_LOCAL_MACHINE, kIfeoSubkey);
    }

    // 2. Restore original System32\lpksetup.exe from verified backup if present
    const std::filesystem::path bak = get_backup_dir() / "lpksetup.exe.orig";
    std::error_code ec;
    if (std::filesystem::exists(bak, ec) && std::filesystem::file_size(bak, ec) > 0) {
        const std::string sys_lpk = get_system_lpksetup_path();
        const std::wstring w_sys_lpk = utf8_to_wide(sys_lpk);

        if (!take_ownership_and_grant_admin(w_sys_lpk, error_out)) {
            return false;
        }

        std::wstring swap_path = w_sys_lpk + L".langswitch_restore_tmp";
        DeleteFileW(swap_path.c_str());
        MoveFileExW(w_sys_lpk.c_str(), swap_path.c_str(), MOVEFILE_REPLACE_EXISTING);

        if (!CopyFileW(bak.wstring().c_str(), w_sys_lpk.c_str(), FALSE)) {
            DWORD err = GetLastError();
            MoveFileExW(swap_path.c_str(), w_sys_lpk.c_str(), MOVEFILE_REPLACE_EXISTING);
            error_out = "Failed restoring original lpksetup.exe (" + std::to_string(err) + ")";
            return false;
        }
        if (!DeleteFileW(swap_path.c_str())) {
            MoveFileExW(swap_path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }

        did_anything = true;
        if (on_log) on_log("RESTORE", "Restored original Windows System32\\lpksetup.exe from backup.");
    }

    if (!did_anything && on_log) {
        on_log("RESTORE", "System files are already in original Microsoft state.");
    }
    return true;
}

int run_lpksetup_compat_mode(const std::vector<std::string>& args) {
    auto parsed = parse_lpksetup_args(args);
    auto on_log = [](const std::string& tag, const std::string& msg) {
        std::cout << "[" << tag << "] " << msg << "\n";
    };

    if (parsed.install) {
        std::atomic<bool> cancel{false};
        std::string err;

        // Direct CAB/folder install via DISM (lpksetup /i [lang] /p <path>)
        if (!parsed.cab_path.empty()) {
            DismEngine dism;
            if (!dism.initialize(err) || !dism.open_online_session(err)) {
                std::cerr << "LangSwitch (lpksetup-compat): " << err << "\n";
                return 1;
            }
            if (std::filesystem::is_directory(parsed.cab_path)) {
                for (const auto& entry : std::filesystem::recursive_directory_iterator(parsed.cab_path)) {
                    if (entry.path().extension() == ".cab") {
                        on_log("DISM", "Installing " + entry.path().string());
                        if (!dism.add_package(entry.path().string(), &cancel, nullptr, err)) {
                            std::cerr << "Error: " << err << "\n";
                            return 1;
                        }
                    }
                }
            } else {
                if (!dism.add_package(parsed.cab_path, &cancel, nullptr, err)) {
                    std::cerr << "Error: " << err << "\n";
                    return 1;
                }
            }
            on_log("DONE", "Installed language pack(s) from " + parsed.cab_path);
            return 0;
        }

        // Language tag install via LangSwitch inline engine
        if (!parsed.langs.empty()) {
            auto os = detect_os_info();
            auto off = detect_office_audit();
            for (const auto& lang_tag : parsed.langs) {
                if (auto item = find_language_by_tag(lang_tag)) {
                    DownloadControl dl_ctrl;
                    std::string cbs_path;
                    download_cbs_lp_inline(*item, os, dl_ctrl, cbs_path, nullptr, on_log, err);
                    std::vector<std::string> lxp_files;
                    if (os.family == OsFamily::Win10Modern || os.family == OsFamily::Win11) {
                        download_lxp_inline(*item, os, dl_ctrl, lxp_files, nullptr, on_log, err);
                    }
                }
                SyncOptions opts;
                opts.target_bcp47 = lang_tag;
                opts.fallback_bcp47 = os.active_ui_lang;
                opts.remove_old_language = os.single_language_lock;
                if (!execute_full_language_switch(opts, os, off, cancel, nullptr, on_log, err)) {
                    std::cerr << "Error: " << err << "\n";
                    return 1;
                }
            }
            return 0;
        }
    }

    if (parsed.uninstall && !parsed.langs.empty()) {
        std::atomic<bool> cancel{false};
        std::string err;
        DismEngine dism;
        if (!dism.initialize(err) || !dism.open_online_session(err)) {
            std::cerr << "Error: " << err << "\n";
            return 1;
        }
        for (const auto& lang_tag : parsed.langs) {
            std::string pkg = dism.find_language_pack_package(lang_tag, err);
            if (!pkg.empty()) {
                on_log("DISM", "Removing " + pkg);
                if (!dism.remove_package_by_name(pkg, &cancel, nullptr, err)) {
                    std::cerr << "Error: " << err << "\n";
                    return 1;
                }
            }
        }
        return 0;
    }

    return 0;
}

} // namespace ls
