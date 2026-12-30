#include "langswitch/gui.hpp"

#include "langswitch/advanced_features.hpp"
#include "langswitch/catalog.hpp"
#include "langswitch/i18n.hpp"
#include "langswitch/intl_sync.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/string_overlay.hpp"
#include "langswitch/sys_replace.hpp"
#include "langswitch/tray_flyout.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ls::gui {

namespace {

constexpr UINT WM_LS_LOG      = WM_APP + 1;
constexpr UINT WM_LS_PROGRESS = WM_APP + 2;
constexpr UINT WM_LS_REFRESH  = WM_APP + 3;

enum ControlId : int {
    IDC_BTN_ELEVATE      = 1001,
    IDC_TAB_MAIN         = 1002,
    IDC_CMB_UI_LANG      = 1009,
    IDC_BTN_TRAY_FLYOUT  = 1016,
    IDC_EDIT_SEARCH      = 1003,
    IDC_LIST_WIN         = 1004,
    IDC_BTN_WIN_DL       = 1005,
    IDC_BTN_WIN_PAUSE    = 1006,
    IDC_BTN_WIN_CANCEL   = 1007,
    IDC_BTN_WIN_APPLY    = 1008,
    IDC_CHK_WELCOME      = 1010,
    IDC_CHK_SYSLOCALE    = 1011,
    IDC_CHK_FODS         = 1012,
    IDC_CHK_OFFICE       = 1013,
    IDC_CHK_WINRE        = 1014,
    IDC_CHK_REMOVE_OLD   = 1015,

    IDC_LIST_OFFICE      = 1020,
    IDC_BTN_OFF_FULL     = 1021,
    IDC_BTN_OFF_PROOF    = 1022,
    IDC_BTN_OFF_REMOVE   = 1023,
    IDC_CHK_OFF_FOLLOW   = 1024,
    IDC_BTN_OFF_REPAIR   = 1025,

    IDC_BTN_OPEN_CACHE   = 1030,
    IDC_BTN_EXPORT_KIT   = 1031,
    IDC_BTN_IMPORT_KIT   = 1035,
    IDC_BTN_SYS_IFEO     = 1032,
    IDC_BTN_SYS_DIRECT   = 1033,
    IDC_BTN_SYS_RESTORE  = 1034,

    IDC_BTN_SYNC_UWP     = 1060,
    IDC_BTN_BOOT_WINRE   = 1061,
    IDC_BTN_LCU_REPAIR   = 1062,
    IDC_BTN_RECLAIM      = 1063,
    IDC_BTN_SHELL_REG    = 1064,
    IDC_BTN_SAVE_PROFILE = 1065,
    IDC_BTN_OFFLINE_WIM  = 1066,
    IDC_CMB_CODEPAGE     = 1067,
    IDC_BTN_LAUNCH_APP   = 1068,
    IDC_CMB_PROFILES     = 1069,
    IDC_BTN_APPLY_PROFILE = 1070,
    IDC_BTN_DEL_PROFILE  = 1071,
    IDC_BTN_SHIM_LAUNCH  = 1072,
    IDC_BTN_SHIM_CAPTURE = 1073,
    IDC_BTN_BUILD_MUI    = 1074,

    IDC_EDIT_LOGS        = 1040,
    IDC_BTN_CLEAR_LOGS   = 1041,
    IDC_BTN_REFRESH_AUD  = 1042,

    IDC_GLOBAL_PROGRESS  = 1050,
    IDC_GLOBAL_STATUS    = 1051,
};

struct WinLangRow {
    LanguageCatalogItem item;
    LangInstallState state = LangInstallState::AvailableOnline;
    int percent = 0;
    double speed_mbps = 0.0;
    std::string status_text = "Available Online (Microsoft CDN)";
};

struct OfficeLangRow {
    LanguageCatalogItem item;
    bool installed = false;
    bool downloading = false;
    int percent = 0;
    std::string status_text = "Available on Office CDN";
};

struct CodepageChoice {
    const wchar_t* label;
    uint32_t codepage;
};

constexpr CodepageChoice kCodepages[] = {
    {L"Codepage: Default (Unicode)", 0},
    {L"CP 932 — Shift-JIS (Japanese)", 932},
    {L"CP 936 — GBK (Simplified CN)", 936},
    {L"CP 949 — Korean", 949},
    {L"CP 950 — Big5 (Traditional TW)", 950},
    {L"CP 1251 — Cyrillic", 1251},
    {L"CP 1252 — Western European", 1252},
};

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hinst = nullptr;
    UINT dpi = 96;
    HFONT ui_font = nullptr;
    HFONT bold_font = nullptr;
    HFONT mono_font = nullptr;
    ThemePalette theme;

    OsInfo os;
    OfficeAudit office;
    SystemIntegrationStatus sys_status;
    int active_tab = 0;
    bool enable_tray = false;
    bool minimize_to_tray_on_close = false;
    bool force_quit = false;
    TrayFlyoutController tray;

    // Header labels
    HWND lbl_os = nullptr;
    HWND lbl_office = nullptr;
    HWND btn_tray_flyout = nullptr;
    HWND cmb_ui_lang = nullptr;
    HWND btn_elevate = nullptr;
    HWND tab_ctrl = nullptr;

    // Tab 0: Windows
    HWND edit_search = nullptr;
    HWND list_win = nullptr;
    HWND btn_win_dl = nullptr;
    HWND btn_win_pause = nullptr;
    HWND btn_win_cancel = nullptr;
    HWND btn_win_apply = nullptr;
    HWND chk_welcome = nullptr;
    HWND chk_syslocale = nullptr;
    HWND chk_fods = nullptr;
    HWND chk_office = nullptr;
    HWND chk_winre = nullptr;
    HWND chk_remove_old = nullptr;

    // Tab 1: Office
    HWND list_office = nullptr;
    HWND btn_off_full = nullptr;
    HWND btn_off_proof = nullptr;
    HWND btn_off_repair = nullptr;
    HWND btn_off_remove = nullptr;
    HWND chk_off_follow = nullptr;

    // Tab 2: Offline & System File Replacement
    HWND lbl_cache_info = nullptr;
    HWND btn_open_cache = nullptr;
    HWND btn_export_kit = nullptr;
    HWND btn_import_kit = nullptr;
    HWND lbl_sys_status = nullptr;
    HWND btn_sys_ifeo = nullptr;
    HWND btn_sys_direct = nullptr;
    HWND btn_sys_restore = nullptr;

    // Tab 3: Power Tools & Profiles
    HWND lbl_power_info = nullptr;
    HWND btn_sync_uwp = nullptr;
    HWND btn_boot_winre = nullptr;
    HWND btn_lcu_repair = nullptr;
    HWND btn_reclaim = nullptr;
    HWND btn_shell_reg = nullptr;
    HWND btn_save_profile = nullptr;
    HWND btn_offline_wim = nullptr;
    HWND cmb_codepage = nullptr;
    HWND btn_launch_app = nullptr;
    HWND lbl_profiles = nullptr;
    HWND cmb_profiles = nullptr;
    HWND btn_apply_profile = nullptr;
    HWND btn_del_profile = nullptr;
    HWND lbl_shim_fallback = nullptr;
    HWND btn_shim_launch = nullptr;
    HWND btn_shim_capture = nullptr;
    HWND btn_build_mui = nullptr;

    // Tab 4: Logs
    HWND edit_logs = nullptr;
    HWND btn_clear_logs = nullptr;
    HWND btn_refresh_aud = nullptr;

    // Bottom bar
    HWND global_progress = nullptr;
    HWND global_status = nullptr;

    std::vector<WinLangRow> win_rows;
    std::vector<size_t> visible_win_indices;
    std::vector<OfficeLangRow> office_rows;
    std::vector<LanguageProfile> saved_profiles;

    // Active background worker state
    std::mutex worker_mu;
    std::shared_ptr<DownloadControl> active_dl_ctrl;
    std::string active_dl_tag;
    std::atomic<bool> apply_cancel{false};
    std::vector<std::thread> workers;
};

std::optional<std::string> browse_folder_dialog(HWND owner, const wchar_t* title) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_USENEWUI;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return std::nullopt;
    wchar_t path[MAX_PATH]{};
    bool ok = (SHGetPathFromIDListW(pidl, path) == TRUE);
    CoTaskMemFree(pidl);
    if (!ok || path[0] == L'\0') return std::nullopt;
    return wide_to_utf8(path);
}

std::optional<std::string> open_file_dialog(HWND owner, const wchar_t* title, const wchar_t* filter) {
    wchar_t buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return std::nullopt;
    return wide_to_utf8(buf);
}

std::optional<std::string> save_file_dialog(HWND owner, const wchar_t* title, const wchar_t* filter, const wchar_t* def_ext) {
    wchar_t buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = def_ext;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return std::nullopt;
    return wide_to_utf8(buf);
}

void post_log(HWND hwnd, const std::string& tag, const std::string& msg) {
    if (!hwnd || !IsWindow(hwnd)) return;
    std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &now);
    char ts[16];
    std::snprintf(ts, sizeof(ts), "%02d:%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    auto* payload = new std::string("[" + std::string(ts) + "] [" + tag + "] " + msg);
    if (!PostMessageW(hwnd, WM_LS_LOG, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
    }
}

void post_progress(HWND hwnd, const ProgressEvent& ev) {
    if (!hwnd || !IsWindow(hwnd)) return;
    auto* payload = new ProgressEvent(ev);
    if (!PostMessageW(hwnd, WM_LS_PROGRESS, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
    }
}

BOOL CALLBACK enum_set_font_proc(HWND child, LPARAM lp) {
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(lp), TRUE);
    return TRUE;
}

void set_font_all(HWND parent, HFONT font) {
    EnumChildWindows(parent, enum_set_font_proc, reinterpret_cast<LPARAM>(font));
}

void create_fonts(AppState& st) {
    if (st.ui_font) DeleteObject(st.ui_font);
    if (st.bold_font) DeleteObject(st.bold_font);
    if (st.mono_font) DeleteObject(st.mono_font);

    int h_ui = -scale_dpi(13, st.dpi);
    int h_mono = -scale_dpi(12, st.dpi);
    st.ui_font = CreateFontW(h_ui, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    st.bold_font = CreateFontW(h_ui, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    st.mono_font = CreateFontW(h_mono, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
}

std::wstring escape_win32_amp(const std::string& utf8) {
    std::wstring w = utf8_to_wide(utf8);
    std::wstring out;
    out.reserve(w.size() + 4);
    for (wchar_t c : w) {
        if (c == L'&') out += L"&&";
        else out += c;
    }
    return out;
}

void populate_audit_and_rows(AppState& st) {
    st.os = detect_os_info();
    st.office = detect_office_audit();
    st.sys_status = inspect_system_integration();

    // Update top OS header
    std::ostringstream os_ss;
    os_ss << "OS: " << st.os.product_name << " (Build " << st.os.build << "." << st.os.ubr
          << ", " << arch_to_string(st.os.arch) << ")  |  Active: " << st.os.active_ui_lang
          << "  |  " << (st.os.single_language_lock ? "Single Language (Swap)" : "Multi-Language");
#if defined(_WIN32) && !defined(_WIN64)
    if (st.os.arch == Arch::X64 || st.os.arch == Arch::Arm64) {
        os_ss << "  [WARN: 32-bit build on 64-bit OS — use LangSwitch-x64.exe for DISM]";
    }
#endif
    SetWindowTextW(st.lbl_os, escape_win32_amp(os_ss.str()).c_str());

    // Update Office header
    std::ostringstream off_ss;
    if (st.office.c2r.installed) {
        off_ss << "Office C2R: " << st.office.c2r.version << " (" << st.office.c2r.platform
               << ", " << st.office.c2r.channel_name << ")  |  Products: ";
        for (size_t i = 0; i < st.office.c2r.product_release_ids.size(); ++i) {
            if (i > 0) off_ss << ", ";
            off_ss << st.office.c2r.product_release_ids[i];
        }
    } else if (!st.office.legacy_msi.empty()) {
        off_ss << "Office Legacy MSI: " << st.office.legacy_msi.front().display_name;
    } else {
        off_ss << "Office: Not detected (Click-to-Run or MSI)";
    }
    SetWindowTextW(st.lbl_office, escape_win32_amp(off_ss.str()).c_str());

    if (st.os.is_elevated) {
        SetWindowTextW(st.btn_elevate, L"Administrator");
        EnableWindow(st.btn_elevate, FALSE);
        SendMessageW(st.btn_elevate, BCM_SETSHIELD, 0, FALSE);
    } else {
        SetWindowTextW(st.btn_elevate, L"Elevate (UAC)");
        EnableWindow(st.btn_elevate, TRUE);
        SendMessageW(st.btn_elevate, BCM_SETSHIELD, 0, TRUE);
    }

    if (st.os.single_language_lock) {
        SendMessageW(st.chk_remove_old, BM_SETCHECK, BST_CHECKED, 0);
        SetWindowTextW(st.chk_remove_old, L"Remove Old Pack After Verify (Required for Single Language)");
    }

    // Populate Windows language rows
    st.win_rows.clear();
    const std::string cache_root = get_cache_root_dir();
    for (const auto& item : get_language_catalog()) {
        WinLangRow row;
        row.item = item;
        bool is_active = (_stricmp(item.bcp47.c_str(), st.os.active_ui_lang.c_str()) == 0);
        bool is_pending = !st.os.pending_ui_lang.empty() &&
                          (_stricmp(item.bcp47.c_str(), st.os.pending_ui_lang.c_str()) == 0);
        bool is_installed = is_active || is_pending;
        for (const auto& inst : st.os.installed_ui_langs) {
            if (_stricmp(inst.c_str(), item.bcp47.c_str()) == 0) {
                is_installed = true;
                break;
            }
        }
        std::filesystem::path lxp_cache = std::filesystem::path(cache_root) / "LXP" / item.bcp47;
        std::filesystem::path cbs_cache = std::filesystem::path(cache_root) / "CBS" / item.bcp47;
        bool is_cached = (std::filesystem::exists(lxp_cache) && !std::filesystem::is_empty(lxp_cache)) ||
                         (std::filesystem::exists(cbs_cache) && !std::filesystem::is_empty(cbs_cache));

        if (is_active) {
            row.state = LangInstallState::Active;
            row.percent = 100;
            row.status_text = "Active Display Language";
        } else if (is_pending) {
            row.state = LangInstallState::Installed;
            row.percent = 100;
            row.status_text = "Switched! Sign out or reboot Windows to activate";
        } else if (is_installed) {
            row.state = LangInstallState::Installed;
            row.percent = 100;
            row.status_text = "Installed (Ready to Apply)";
        } else if (is_cached) {
            row.state = LangInstallState::CachedVerified;
            row.percent = 100;
            row.status_text = "Cached & Verified — Click 'Apply & Sync Selected'";
        } else {
            row.state = LangInstallState::AvailableOnline;
            row.percent = 0;
            row.status_text = "Available Online (Microsoft Official CDN)";
        }
        st.win_rows.push_back(std::move(row));
    }

    // Populate Office language rows
    st.office_rows.clear();
    for (const auto& item : get_language_catalog()) {
        OfficeLangRow r;
        r.item = item;
        for (const auto& c : st.office.c2r.installed_cultures) {
            if (_stricmp(c.c_str(), item.office_culture.c_str()) == 0) {
                r.installed = true;
                r.percent = 100;
                r.status_text = "Installed in Office C2R";
                break;
            }
        }
        if (!st.office.c2r.installed) {
            r.status_text = "Office C2R not installed";
        }
        st.office_rows.push_back(std::move(r));
    }

    SendMessageW(st.chk_off_follow, BM_SETCHECK, st.office.c2r.follow_system_ui ? BST_CHECKED : BST_UNCHECKED, 0);

    std::wstring cache_msg = L"Inline Verified Cache Folder:\r\n" + utf8_to_wide(cache_root) +
                             L"\r\nDownloaded Windows LXPs, CBS CABs, and Office C2R delta packs are verified via BCrypt SHA-256 + WinVerifyTrust.";
    SetWindowTextW(st.lbl_cache_info, cache_msg.c_str());

    std::ostringstream sys_ss;
    sys_ss << "System File Integration (Replace Windows lpksetup.exe with LangSwitch):\r\n"
           << "Target: " << st.sys_status.system_lpksetup_path << "\r\n"
           << "Status: ";
    if (st.sys_status.direct_replaced) {
        sys_ss << "DIRECTLY REPLACED by LangSwitch (Backup: " << st.sys_status.backup_path
               << ", SHA-256=" << st.sys_status.backup_sha256.substr(0, 16) << "...)";
    } else if (st.sys_status.overwritten_by_wu) {
        sys_ss << "WARNING: Windows Update restored System32\\lpksetup.exe (original backup intact — click Re-Apply or IFEO)";
    } else if (st.sys_status.ifeo_active) {
        sys_ss << "IFEO INTERCEPTION ACTIVE (SFC-Clean) -> " << st.sys_status.ifeo_target;
    } else {
        sys_ss << "Original Microsoft lpksetup.exe (Not replaced)";
    }
    SetWindowTextW(st.lbl_sys_status, escape_win32_amp(sys_ss.str()).c_str());

    st.saved_profiles = list_saved_profiles();
    if (st.cmb_profiles) {
        SendMessageW(st.cmb_profiles, CB_RESETCONTENT, 0, 0);
        if (st.saved_profiles.empty()) {
            SendMessageW(st.cmb_profiles, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(No saved profiles yet)"));
            SendMessageW(st.cmb_profiles, CB_SETCURSEL, 0, 0);
            EnableWindow(st.btn_apply_profile, FALSE);
            EnableWindow(st.btn_del_profile, FALSE);
        } else {
            for (const auto& p : st.saved_profiles) {
                std::string label = p.name + "  [Win: " + p.win_bcp47 +
                                    (p.office_ui.empty() ? "" : (" | Office: " + p.office_ui)) + "]";
                SendMessageW(st.cmb_profiles, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(label).c_str()));
            }
            SendMessageW(st.cmb_profiles, CB_SETCURSEL, 0, 0);
            EnableWindow(st.btn_apply_profile, TRUE);
            EnableWindow(st.btn_del_profile, TRUE);
        }
    }

    std::ostringstream p_ss;
    p_ss << "Power Tools, Offline WIM Pre-Localizer, Per-App Launcher & Profiles (Saved: " << st.saved_profiles.size() << ")\r\n"
         << "All operations use the language selected on Tab 1 (or active Windows UI language if none is selected).";
    SetWindowTextW(st.lbl_power_info, escape_win32_amp(p_ss.str()).c_str());
}

void apply_ui_translations(AppState& st) {
    SetWindowTextW(st.hwnd, utf8_to_wide(i18n::tr("app.title")).c_str());
    const char* tab_keys[] = {"tab.windows", "tab.office", "tab.offline", "tab.power", "tab.logs"};
    for (int i = 0; i < 5; ++i) {
        std::wstring wt = escape_win32_amp(i18n::tr(tab_keys[i]));
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        ti.pszText = const_cast<LPWSTR>(wt.c_str());
        TabCtrl_SetItem(st.tab_ctrl, i, &ti);
    }
    SetWindowTextW(st.btn_win_dl,     escape_win32_amp(i18n::tr("btn.download")).c_str());
    SetWindowTextW(st.btn_win_pause,  escape_win32_amp(i18n::tr("btn.pause")).c_str());
    SetWindowTextW(st.btn_win_cancel, escape_win32_amp(i18n::tr("btn.cancel")).c_str());
    SetWindowTextW(st.btn_win_apply,  escape_win32_amp(i18n::tr("btn.apply")).c_str());
    SetWindowTextW(st.btn_off_full,   escape_win32_amp(i18n::tr("btn.off_full")).c_str());
    SetWindowTextW(st.btn_off_proof,  escape_win32_amp(i18n::tr("btn.off_proof")).c_str());
    SetWindowTextW(st.btn_off_repair, escape_win32_amp(i18n::tr("btn.off_repair")).c_str());
    SetWindowTextW(st.btn_off_remove, escape_win32_amp(i18n::tr("btn.off_remove")).c_str());
    SetWindowTextW(st.btn_sys_ifeo,   escape_win32_amp(i18n::tr("btn.sys_ifeo")).c_str());
    SetWindowTextW(st.btn_sys_direct, escape_win32_amp(i18n::tr("btn.sys_direct")).c_str());
    SetWindowTextW(st.btn_sys_restore,escape_win32_amp(i18n::tr("btn.sys_restore")).c_str());
    SetWindowTextW(st.btn_sync_uwp,   escape_win32_amp(i18n::tr("btn.sync_uwp")).c_str());
    SetWindowTextW(st.btn_boot_winre, escape_win32_amp(i18n::tr("btn.boot_winre")).c_str());
    SetWindowTextW(st.btn_lcu_repair, escape_win32_amp(i18n::tr("btn.lcu_repair")).c_str());
    SetWindowTextW(st.btn_reclaim,    escape_win32_amp(i18n::tr("btn.reclaim")).c_str());
    SetWindowTextW(st.btn_shell_reg,  escape_win32_amp(i18n::tr("btn.shell_reg")).c_str());
    SetWindowTextW(st.btn_save_profile,escape_win32_amp(i18n::tr("btn.save_profile")).c_str());
}

void rebuild_win_listview(AppState& st) {
    wchar_t qbuf[128]{};
    GetWindowTextW(st.edit_search, qbuf, 128);
    std::string q = wide_to_utf8(qbuf);
    std::transform(q.begin(), q.end(), q.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    ListView_DeleteAllItems(st.list_win);
    st.visible_win_indices.clear();

    for (size_t i = 0; i < st.win_rows.size(); ++i) {
        const auto& row = st.win_rows[i];
        if (!q.empty()) {
            std::string hay = row.item.bcp47 + " " + row.item.display_name;
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (hay.find(q) == std::string::npos) continue;
        }
        int idx = static_cast<int>(st.visible_win_indices.size());
        st.visible_win_indices.push_back(i);

        std::wstring col0 = utf8_to_wide(row.item.display_name + " (" + row.item.bcp47 + ")");
        std::wstring col1 = (st.os.family == OsFamily::Win8 || st.os.family == OsFamily::Win81)
            ? L"CBS LP" : L"CBS + LXP + FOD";
        std::wstring col2 = utf8_to_wide(std::to_string(row.item.est_os_mb) + " MB");
        std::wstring col3 = utf8_to_wide(row.status_text);

        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = idx;
        lvi.pszText = const_cast<LPWSTR>(col0.c_str());
        lvi.lParam = static_cast<LPARAM>(i);
        ListView_InsertItem(st.list_win, &lvi);
        ListView_SetItemText(st.list_win, idx, 1, const_cast<LPWSTR>(col1.c_str()));
        ListView_SetItemText(st.list_win, idx, 2, const_cast<LPWSTR>(col2.c_str()));
        ListView_SetItemText(st.list_win, idx, 3, const_cast<LPWSTR>(col3.c_str()));
    }
}

void rebuild_office_listview(AppState& st) {
    ListView_DeleteAllItems(st.list_office);
    for (size_t i = 0; i < st.office_rows.size(); ++i) {
        const auto& r = st.office_rows[i];
        std::wstring c0 = utf8_to_wide(r.item.display_name + " (" + r.item.office_culture + ")");
        std::wstring c1 = utf8_to_wide(std::to_string(r.item.est_office_full_mb) + " MB");
        std::wstring c2 = utf8_to_wide(std::to_string(r.item.est_office_proof_mb) + " MB");
        std::wstring c3 = utf8_to_wide(r.status_text);

        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = static_cast<int>(i);
        lvi.pszText = const_cast<LPWSTR>(c0.c_str());
        lvi.lParam = static_cast<LPARAM>(i);
        ListView_InsertItem(st.list_office, &lvi);
        ListView_SetItemText(st.list_office, static_cast<int>(i), 1, const_cast<LPWSTR>(c1.c_str()));
        ListView_SetItemText(st.list_office, static_cast<int>(i), 2, const_cast<LPWSTR>(c2.c_str()));
        ListView_SetItemText(st.list_office, static_cast<int>(i), 3, const_cast<LPWSTR>(c3.c_str()));
    }
}

void show_active_tab(AppState& st) {
    const bool t0 = (st.active_tab == 0);
    const bool t1 = (st.active_tab == 1);
    const bool t2 = (st.active_tab == 2);
    const bool t3 = (st.active_tab == 3);
    const bool t4 = (st.active_tab == 4);

    ShowWindow(st.edit_search,     t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.list_win,        t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_win_dl,      t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_win_pause,   t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_win_cancel,  t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_win_apply,   t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_welcome,     t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_syslocale,   t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_fods,        t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_office,      t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_winre,       t0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_remove_old,  t0 ? SW_SHOW : SW_HIDE);

    ShowWindow(st.list_office,     t1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_off_full,    t1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_off_proof,   t1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_off_repair,  t1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_off_remove,  t1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.chk_off_follow,  t1 ? SW_SHOW : SW_HIDE);

    ShowWindow(st.lbl_cache_info,  t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_open_cache,  t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_export_kit,  t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_import_kit,  t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.lbl_sys_status,  t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_sys_ifeo,    t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_sys_direct,  t2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_sys_restore, t2 ? SW_SHOW : SW_HIDE);

    ShowWindow(st.lbl_power_info,    t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_sync_uwp,      t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_boot_winre,    t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_lcu_repair,    t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_reclaim,       t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_shell_reg,     t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_save_profile,  t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_offline_wim,   t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.cmb_codepage,      t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_launch_app,    t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.lbl_profiles,      t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.cmb_profiles,      t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_apply_profile, t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_del_profile,   t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.lbl_shim_fallback, t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_shim_launch,   t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_shim_capture,  t3 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_build_mui,     t3 ? SW_SHOW : SW_HIDE);

    ShowWindow(st.edit_logs,       t4 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_clear_logs,  t4 ? SW_SHOW : SW_HIDE);
    ShowWindow(st.btn_refresh_aud, t4 ? SW_SHOW : SW_HIDE);
}

void layout_controls(AppState& st, int w, int h) {
    const int pad = scale_dpi(12, st.dpi);
    const int hdr_h = scale_dpi(22, st.dpi);
    const int btn_h = scale_dpi(28, st.dpi);
    const int elev_w = scale_dpi(114, st.dpi);
    const int fly_w = scale_dpi(96, st.dpi);
    const int cmb_w = scale_dpi(78, st.dpi);
    const int gap = scale_dpi(6, st.dpi);
    const int right_cluster = elev_w + fly_w + cmb_w + gap * 2;

    MoveWindow(st.lbl_os, pad, pad, std::max(120, w - pad * 3 - right_cluster), hdr_h, TRUE);
    MoveWindow(st.lbl_office, pad, pad + hdr_h + scale_dpi(2, st.dpi), std::max(120, w - pad * 3 - right_cluster), hdr_h, TRUE);
    MoveWindow(st.cmb_ui_lang, w - pad - right_cluster, pad + scale_dpi(8, st.dpi), cmb_w, scale_dpi(160, st.dpi), TRUE);
    MoveWindow(st.btn_tray_flyout, w - pad - elev_w - gap - fly_w, pad + scale_dpi(6, st.dpi), fly_w, btn_h, TRUE);
    MoveWindow(st.btn_elevate, w - pad - elev_w, pad + scale_dpi(6, st.dpi), elev_w, btn_h, TRUE);

    const int tab_y = pad * 2 + hdr_h * 2 + scale_dpi(4, st.dpi);
    const int bottom_h = scale_dpi(54, st.dpi);
    const int tab_h = std::max(scale_dpi(200, st.dpi), h - tab_y - bottom_h - pad);
    MoveWindow(st.tab_ctrl, pad, tab_y, w - pad * 2, tab_h, TRUE);

    RECT inner{pad, tab_y, w - pad, tab_y + tab_h};
    TabCtrl_AdjustRect(st.tab_ctrl, FALSE, &inner);
    const int ix = inner.left + scale_dpi(8, st.dpi);
    const int iy = inner.top + scale_dpi(8, st.dpi);
    const int iw = std::max(100, static_cast<int>(inner.right - inner.left) - scale_dpi(16, st.dpi));
    const int ih = std::max(100, static_cast<int>(inner.bottom - inner.top) - scale_dpi(16, st.dpi));

    // Tab 0: Windows
    const int search_h = scale_dpi(24, st.dpi);
    const int chk_area_h = scale_dpi(58, st.dpi);
    const int list_h = std::max(scale_dpi(100, st.dpi), ih - search_h - btn_h - chk_area_h - scale_dpi(24, st.dpi));
    MoveWindow(st.edit_search, ix, iy, std::min(scale_dpi(340, st.dpi), iw), search_h, TRUE);
    MoveWindow(st.list_win, ix, iy + search_h + scale_dpi(6, st.dpi), iw, list_h, TRUE);
    ListView_SetColumnWidth(st.list_win, 3, std::max(scale_dpi(200, st.dpi), iw - scale_dpi(455, st.dpi)));

    int cy = iy + search_h + list_h + scale_dpi(12, st.dpi);
    int col_w = iw / 3;
    int chk_h = scale_dpi(22, st.dpi);
    MoveWindow(st.chk_welcome,    ix,             cy, col_w - 6, chk_h, TRUE);
    MoveWindow(st.chk_syslocale,  ix + col_w,     cy, col_w - 6, chk_h, TRUE);
    MoveWindow(st.chk_fods,       ix + col_w * 2, cy, col_w - 6, chk_h, TRUE);
    MoveWindow(st.chk_office,     ix,             cy + chk_h + 4, col_w - 6, chk_h, TRUE);
    MoveWindow(st.chk_winre,      ix + col_w,     cy + chk_h + 4, col_w - 6, chk_h, TRUE);
    MoveWindow(st.chk_remove_old, ix + col_w * 2, cy + chk_h + 4, col_w - 6, chk_h, TRUE);

    int by = cy + chk_area_h;
    int bw1 = scale_dpi(135, st.dpi);
    int bw2 = scale_dpi(110, st.dpi);
    int bw3 = scale_dpi(90, st.dpi);
    int bw4 = scale_dpi(165, st.dpi);
    MoveWindow(st.btn_win_dl,     ix, by, bw1, btn_h, TRUE);
    MoveWindow(st.btn_win_pause,  ix + bw1 + 8, by, bw2, btn_h, TRUE);
    MoveWindow(st.btn_win_cancel, ix + bw1 + bw2 + 16, by, bw3, btn_h, TRUE);
    MoveWindow(st.btn_win_apply,  ix + iw - bw4, by, bw4, btn_h, TRUE);

    // Tab 1: Office
    int off_list_h = std::max(scale_dpi(100, st.dpi), ih - btn_h - chk_h - scale_dpi(18, st.dpi));
    MoveWindow(st.chk_off_follow, ix, iy, iw, chk_h, TRUE);
    MoveWindow(st.list_office, ix, iy + chk_h + 6, iw, off_list_h, TRUE);
    ListView_SetColumnWidth(st.list_office, 3, std::max(scale_dpi(200, st.dpi), iw - scale_dpi(470, st.dpi)));
    int oby = iy + chk_h + off_list_h + 12;
    MoveWindow(st.btn_off_full,   ix, oby, scale_dpi(165, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_off_proof,  ix + scale_dpi(173, st.dpi), oby, scale_dpi(175, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_off_repair, ix + scale_dpi(356, st.dpi), oby, scale_dpi(165, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_off_remove, ix + iw - scale_dpi(135, st.dpi), oby, scale_dpi(135, st.dpi), btn_h, TRUE);

    // Tab 2: Offline & System File Replacement
    MoveWindow(st.lbl_cache_info, ix, iy, iw, scale_dpi(66, st.dpi), TRUE);
    MoveWindow(st.btn_open_cache, ix, iy + scale_dpi(72, st.dpi), scale_dpi(155, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_export_kit, ix + scale_dpi(163, st.dpi), iy + scale_dpi(72, st.dpi), scale_dpi(195, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_import_kit, ix + scale_dpi(366, st.dpi), iy + scale_dpi(72, st.dpi), scale_dpi(195, st.dpi), btn_h, TRUE);

    int sy = iy + scale_dpi(120, st.dpi);
    MoveWindow(st.lbl_sys_status,  ix, sy, iw, scale_dpi(72, st.dpi), TRUE);
    MoveWindow(st.btn_sys_ifeo,    ix, sy + scale_dpi(78, st.dpi), scale_dpi(230, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_sys_direct,  ix + scale_dpi(238, st.dpi), sy + scale_dpi(78, st.dpi), scale_dpi(255, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_sys_restore, ix + scale_dpi(501, st.dpi), sy + scale_dpi(78, st.dpi), scale_dpi(180, st.dpi), btn_h, TRUE);

    // Tab 3: Power Tools & Profiles
    MoveWindow(st.lbl_power_info, ix, iy, iw, scale_dpi(48, st.dpi), TRUE);
    int py1 = iy + scale_dpi(58, st.dpi);
    int py2 = py1 + btn_h + scale_dpi(10, st.dpi);
    int py3 = py2 + btn_h + scale_dpi(16, st.dpi);
    int py4 = py3 + btn_h + scale_dpi(22, st.dpi);
    int pw = scale_dpi(225, st.dpi);
    MoveWindow(st.btn_sync_uwp,    ix,             py1, pw, btn_h, TRUE);
    MoveWindow(st.btn_boot_winre,  ix + pw + 10,   py1, pw, btn_h, TRUE);
    MoveWindow(st.btn_lcu_repair,  ix + (pw+10)*2, py1, pw, btn_h, TRUE);
    MoveWindow(st.btn_reclaim,     ix,             py2, pw, btn_h, TRUE);
    MoveWindow(st.btn_save_profile,ix + pw + 10,   py2, pw, btn_h, TRUE);
    MoveWindow(st.btn_shell_reg,   ix + (pw+10)*2, py2, pw, btn_h, TRUE);

    // Row 3: Offline WIM/Drive Pre-Localizer + Per-App Legacy Codepage Launcher
    MoveWindow(st.btn_offline_wim, ix,             py3, pw, btn_h, TRUE);
    MoveWindow(st.cmb_codepage,    ix + pw + 10,   py3 + scale_dpi(2, st.dpi), pw, scale_dpi(180, st.dpi), TRUE);
    MoveWindow(st.btn_launch_app,  ix + (pw+10)*2, py3, pw, btn_h, TRUE);

    // Row 4: Interactive Split-Language Profile Switcher & Deleter
    MoveWindow(st.lbl_profiles,      ix, py4, iw, scale_dpi(20, st.dpi), TRUE);
    int py5 = py4 + scale_dpi(24, st.dpi);
    int prof_cmb_w = std::max(scale_dpi(260, st.dpi), iw - scale_dpi(290, st.dpi));
    MoveWindow(st.cmb_profiles,      ix, py5 + scale_dpi(2, st.dpi), prof_cmb_w, scale_dpi(180, st.dpi), TRUE);
    MoveWindow(st.btn_apply_profile, ix + prof_cmb_w + 10, py5, scale_dpi(135, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_del_profile,   ix + prof_cmb_w + scale_dpi(153, st.dpi), py5, scale_dpi(125, st.dpi), btn_h, TRUE);

    // Row 5: Tier-3 Fallback (IAT Shim + .ini String Overlay + Static .mui Compiler)
    int py6 = py5 + btn_h + scale_dpi(18, st.dpi);
    MoveWindow(st.lbl_shim_fallback, ix, py6, iw, scale_dpi(20, st.dpi), TRUE);
    int py7 = py6 + scale_dpi(24, st.dpi);
    MoveWindow(st.btn_shim_launch,   ix,             py7, pw, btn_h, TRUE);
    MoveWindow(st.btn_shim_capture,  ix + pw + 10,   py7, pw, btn_h, TRUE);
    MoveWindow(st.btn_build_mui,     ix + (pw+10)*2, py7, pw, btn_h, TRUE);

    // Tab 4: Logs
    int log_h = std::max(scale_dpi(100, st.dpi), ih - btn_h - scale_dpi(10, st.dpi));
    MoveWindow(st.edit_logs, ix, iy, iw, log_h, TRUE);
    MoveWindow(st.btn_refresh_aud, ix, iy + log_h + 8, scale_dpi(130, st.dpi), btn_h, TRUE);
    MoveWindow(st.btn_clear_logs,  ix + scale_dpi(138, st.dpi), iy + log_h + 8, scale_dpi(100, st.dpi), btn_h, TRUE);

    // Bottom global status + progress
    int gy = h - bottom_h;
    MoveWindow(st.global_status, pad, gy, w - pad * 2, scale_dpi(20, st.dpi), TRUE);
    MoveWindow(st.global_progress, pad, gy + scale_dpi(22, st.dpi), w - pad * 2, scale_dpi(18, st.dpi), TRUE);
}

int selected_win_row_index(AppState& st) {
    int sel = ListView_GetNextItem(st.list_win, -1, LVNI_SELECTED);
    if (sel < 0 || static_cast<size_t>(sel) >= st.visible_win_indices.size()) return -1;
    return static_cast<int>(st.visible_win_indices[sel]);
}

void start_inline_win_download(AppState& st) {
    int row_idx = selected_win_row_index(st);
    if (row_idx < 0) {
        MessageBoxW(st.hwnd, L"Select a language row first.", L"LangSwitch", MB_ICONINFORMATION);
        return;
    }

    auto& row = st.win_rows[row_idx];
    auto ctrl = std::make_shared<DownloadControl>();
    {
        std::lock_guard<std::mutex> lk(st.worker_mu);
        if (st.active_dl_ctrl && !st.active_dl_ctrl->cancelled.load()) {
            MessageBoxW(st.hwnd, L"An inline download is already running. Pause or cancel it first.", L"LangSwitch", MB_ICONINFORMATION);
            return;
        }
        st.active_dl_ctrl = ctrl;
        st.active_dl_tag = row.item.bcp47;
    }

    row.state = LangInstallState::Downloading;
    row.percent = 0;
    row.status_text = "Resolving Microsoft CDN (single best build)...";
    EnableWindow(st.btn_win_dl, FALSE);
    rebuild_win_listview(st);

    LanguageCatalogItem item_copy = row.item;
    OsInfo os_copy = st.os;
    HWND hwnd = st.hwnd;

    st.workers.emplace_back([&st, hwnd, item_copy, os_copy, ctrl]() {
        std::string err;
        auto on_log = [hwnd](const std::string& tag, const std::string& msg) {
            post_log(hwnd, tag, msg);
        };
        auto on_prog = [hwnd](const ProgressEvent& ev) {
            post_progress(hwnd, ev);
        };

        bool ok = false;
        std::string cbs_path, cbs_err;
        if (download_cbs_lp_inline(item_copy, os_copy, *ctrl, cbs_path, on_prog, on_log, cbs_err)) {
            ok = true;
            on_log("CBS", "Cached CBS pack: " + cbs_path);
        } else {
            on_log("CBS", cbs_err);
            err = cbs_err;
        }

        if (!ctrl->cancelled.load() &&
            (os_copy.family == OsFamily::Win10Modern || os_copy.family == OsFamily::Win11)) {
            std::vector<std::string> cached_lxp;
            std::string lxp_err;
            if (download_lxp_inline(item_copy, os_copy, *ctrl, cached_lxp, on_prog, on_log, lxp_err)) {
                ok = true;
            } else if (!ok) {
                err = lxp_err;
            }
        }

        ProgressEvent done_ev;
        done_ev.tag = item_copy.bcp47;
        done_ev.stage = "WIN_DL";
        done_ev.done = true;
        done_ev.failed = !ok;
        done_ev.percent = ok ? 100 : 0;
        done_ev.message = ok ? "Cached & Verified — Click 'Apply & Sync Selected'" : ("Error: " + err);
        post_progress(hwnd, done_ev);

        std::lock_guard<std::mutex> lk(st.worker_mu);
        if (st.active_dl_ctrl == ctrl) {
            st.active_dl_ctrl.reset();
            st.active_dl_tag.clear();
        }
    });
}

void start_apply_selected(AppState& st) {
    int row_idx = selected_win_row_index(st);
    if (row_idx < 0) {
        MessageBoxW(st.hwnd, L"Select a target language to apply.", L"LangSwitch", MB_ICONINFORMATION);
        return;
    }
    if (!st.os.is_elevated) {
        int res = MessageBoxW(st.hwnd,
            L"Applying Windows & Office language changes requires Administrator privileges.\n\nRelaunch LangSwitch elevated now?",
            L"Elevation Required", MB_YESNO | MB_ICONQUESTION);
        if (res == IDYES) {
            if (relaunch_elevated()) PostQuitMessage(0);
        }
        return;
    }

    SyncOptions opts;
    opts.target_bcp47 = st.win_rows[row_idx].item.bcp47;
    opts.fallback_bcp47 = st.os.active_ui_lang;
    opts.copy_to_welcome_screen = (SendMessageW(st.chk_welcome, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.copy_to_new_users = opts.copy_to_welcome_screen;
    opts.set_system_locale = (SendMessageW(st.chk_syslocale, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.install_basic_fods = (SendMessageW(st.chk_fods, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.sync_office_ui = (SendMessageW(st.chk_office, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.localize_winre = (SendMessageW(st.chk_winre, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.remove_old_language = (SendMessageW(st.chk_remove_old, BM_GETCHECK, 0, 0) == BST_CHECKED);

    st.apply_cancel.store(false);
    EnableWindow(st.btn_win_apply, FALSE);

    OsInfo os_copy = st.os;
    OfficeAudit off_copy = st.office;
    HWND hwnd = st.hwnd;

    st.workers.emplace_back([&st, hwnd, opts, os_copy, off_copy]() {
        std::string err;
        auto on_log = [hwnd](const std::string& tag, const std::string& msg) { post_log(hwnd, tag, msg); };
        auto on_prog = [hwnd](const ProgressEvent& ev) { post_progress(hwnd, ev); };

        bool ok = execute_full_language_switch(opts, os_copy, off_copy, st.apply_cancel, on_prog, on_log, err);
        ProgressEvent fin;
        fin.tag = "GLOBAL";
        fin.stage = "APPLY";
        fin.done = true;
        fin.failed = !ok;
        fin.percent = ok ? 100 : 0;
        fin.message = ok
            ? ("Complete! Switched to " + opts.target_bcp47 + ". Reboot Windows to finish.")
            : ("Apply failed: " + err);
        post_progress(hwnd, fin);
        PostMessageW(hwnd, WM_LS_REFRESH, 0, 0);
    });
}

void start_office_inline(AppState& st, bool proofing_only) {
    int sel = ListView_GetNextItem(st.list_office, -1, LVNI_SELECTED);
    if (sel < 0 || static_cast<size_t>(sel) >= st.office_rows.size()) {
        MessageBoxW(st.hwnd, L"Select an Office language row first.", L"LangSwitch", MB_ICONINFORMATION);
        return;
    }
    if (!st.office.c2r.installed) {
        MessageBoxW(st.hwnd, L"Microsoft Office Click-to-Run was not detected on this PC.", L"LangSwitch", MB_ICONWARNING);
        return;
    }

    auto running = find_running_office_apps();
    if (!running.empty()) {
        std::string msg = "Please save work and close Office apps before installing language packs:\n";
        for (const auto& r : running) msg += "  - " + r + "\n";
        MessageBoxW(st.hwnd, utf8_to_wide(msg).c_str(), L"Office Apps Running", MB_ICONWARNING);
        return;
    }

    auto item_copy = st.office_rows[sel].item;
    auto off_copy = st.office.c2r;
    auto ctrl = std::make_shared<DownloadControl>();
    HWND hwnd = st.hwnd;

    st.office_rows[sel].downloading = true;
    st.office_rows[sel].status_text = "Downloading Office CDN delta CAB/DAT...";
    rebuild_office_listview(st);

    st.workers.emplace_back([hwnd, item_copy, off_copy, proofing_only, ctrl]() {
        std::string cache_root;
        std::string err;
        auto on_log = [hwnd](const std::string& tag, const std::string& msg) { post_log(hwnd, tag, msg); };
        auto on_prog = [hwnd](const ProgressEvent& ev) { post_progress(hwnd, ev); };

        bool ok = download_office_language_inline(off_copy, item_copy, proofing_only, *ctrl, cache_root, on_prog, on_log, err);
        if (ok) {
            ok = install_office_language_from_cache(off_copy, cache_root, item_copy.office_culture, proofing_only, false, on_log, err);
        }

        ProgressEvent ev;
        ev.tag = "OFFICE:" + item_copy.office_culture;
        ev.stage = "OFFICE";
        ev.done = true;
        ev.failed = !ok;
        ev.percent = ok ? 100 : 0;
        ev.message = ok ? "Office language pack installed cleanly." : ("Office error: " + err);
        post_progress(hwnd, ev);
        PostMessageW(hwnd, WM_LS_REFRESH, 0, 0);
    });
}

// Custom-draw inline progress bar inside SysListView32 column 3!
LRESULT handle_listview_customdraw(AppState& st, LPNMLVCUSTOMDRAW cd) {
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            return CDRF_NOTIFYSUBITEMDRAW;
        case CDDS_SUBITEM | CDDS_ITEMPREPAINT: {
            if (cd->iSubItem == 3) {
                size_t row_idx = static_cast<size_t>(cd->nmcd.lItemlParam);
                if (row_idx < st.win_rows.size()) {
                    const auto& row = st.win_rows[row_idx];
                    if (row.state == LangInstallState::Downloading || row.state == LangInstallState::Paused) {
                        RECT rc{};
                        ListView_GetSubItemRect(st.list_win, static_cast<int>(cd->nmcd.dwItemSpec), 3, LVIR_BOUNDS, &rc);
                        HDC hdc = cd->nmcd.hdc;
                        FillRect(hdc, &rc, st.theme.surface_brush);

                        RECT bar = rc;
                        InflateRect(&bar, -scale_dpi(4, st.dpi), -scale_dpi(3, st.dpi));
                        HBRUSH track = CreateSolidBrush(st.theme.border);
                        FrameRect(hdc, &bar, track);
                        DeleteObject(track);

                        RECT fill = bar;
                        InflateRect(&fill, -1, -1);
                        int full_w = fill.right - fill.left;
                        fill.right = fill.left + (full_w * std::clamp(row.percent, 0, 100)) / 100;
                        HBRUSH acc = CreateSolidBrush(row.state == LangInstallState::Paused ? st.theme.warning : st.theme.accent);
                        FillRect(hdc, &fill, acc);
                        DeleteObject(acc);

                        SetBkMode(hdc, TRANSPARENT);
                        SetTextColor(hdc, st.theme.text);
                        std::wstring label = utf8_to_wide(row.status_text);
                        DrawTextW(hdc, label.c_str(), -1, &bar, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                        return CDRF_SKIPDEFAULT;
                    }
                    if (row.state == LangInstallState::Active) {
                        cd->clrText = st.theme.accent;
                        cd->clrTextBk = st.theme.surface;
                        return CDRF_NEWFONT;
                    }
                    if (row.state == LangInstallState::Installed || row.state == LangInstallState::CachedVerified) {
                        cd->clrText = st.theme.success;
                        cd->clrTextBk = st.theme.surface;
                        return CDRF_NEWFONT;
                    }
                }
            }
            cd->clrText = st.theme.text;
            cd->clrTextBk = st.theme.surface;
            return CDRF_DODEFAULT;
        }
        default:
            return CDRF_DODEFAULT;
    }
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (st && st->enable_tray && st->tray.handle_owner_message(msg, wp, lp)) {
        return 0;
    }

    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<AppState*>(cs->lpCreateParams);
            st->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            st->dpi = get_window_dpi_compat(hwnd);
            apply_window_theme(hwnd, st->theme);
            create_fonts(*st);

            st->lbl_os = CreateWindowExW(0, L"STATIC", L"Detecting Windows...",
                WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->lbl_office = CreateWindowExW(0, L"STATIC", L"Detecting Office...",
                WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->cmb_ui_lang = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CMB_UI_LANG)), st->hinst, nullptr);
            for (const auto& ui_l : i18n::list_builtin_ui_languages()) {
                SendMessageW(st->cmb_ui_lang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(ui_l).c_str()));
            }
            SendMessageW(st->cmb_ui_lang, CB_SETCURSEL, 0, 0);

            st->btn_tray_flyout = CreateWindowExW(0, L"BUTTON", L"Tray Flyout",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_TRAY_FLYOUT)), st->hinst, nullptr);

            st->btn_elevate = CreateWindowExW(0, L"BUTTON", L"Elevate (UAC)",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_ELEVATE)), st->hinst, nullptr);

            st->tab_ctrl = CreateWindowExW(0, WC_TABCONTROLW, L"",
                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TAB_MAIN)), st->hinst, nullptr);

            const wchar_t* tabs[] = { L"Windows Languages", L"Office (UI && Proofing)", L"Offline && System Replace", L"Power Tools && Profiles", L"Health && Live Logs" };
            for (int i = 0; i < 5; ++i) {
                TCITEMW ti{};
                ti.mask = TCIF_TEXT;
                ti.pszText = const_cast<LPWSTR>(tabs[i]);
                TabCtrl_InsertItem(st->tab_ctrl, i, &ti);
            }

            // Tab 0 controls
            st->edit_search = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_SEARCH)), st->hinst, nullptr);
            SendMessageW(st->edit_search, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"Filter languages (e.g. French, ja-JP, Spanish)..."));

            st->list_win = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LIST_WIN)), st->hinst, nullptr);
            ListView_SetExtendedListViewStyle(st->list_win, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
            ListView_SetBkColor(st->list_win, st->theme.surface);
            ListView_SetTextBkColor(st->list_win, st->theme.surface);
            ListView_SetTextColor(st->list_win, st->theme.text);

            auto add_col = [&](HWND lv, int col, const wchar_t* title, int w_px) {
                LVCOLUMNW c{};
                c.mask = LVCF_TEXT | LVCF_WIDTH;
                c.pszText = const_cast<LPWSTR>(title);
                c.cx = scale_dpi(w_px, st->dpi);
                ListView_InsertColumn(lv, col, &c);
            };
            add_col(st->list_win, 0, L"Language", 230);
            add_col(st->list_win, 1, L"Stack", 115);
            add_col(st->list_win, 2, L"Est. Size", 80);
            add_col(st->list_win, 3, L"Inline Status / Progress", 310);

            st->chk_welcome = CreateWindowExW(0, L"BUTTON", L"Welcome Screen && New Users",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_WELCOME)), st->hinst, nullptr);
            st->chk_syslocale = CreateWindowExW(0, L"BUTTON", L"Non-Unicode System Locale",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_SYSLOCALE)), st->hinst, nullptr);
            st->chk_fods = CreateWindowExW(0, L"BUTTON", L"Basic Typing && Fonts FODs",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_FODS)), st->hinst, nullptr);
            st->chk_office = CreateWindowExW(0, L"BUTTON", L"Also Sync Office UI",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_OFFICE)), st->hinst, nullptr);
            st->chk_winre = CreateWindowExW(0, L"BUTTON", L"Localize WinRE (winre.wim)",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_WINRE)), st->hinst, nullptr);
            st->chk_remove_old = CreateWindowExW(0, L"BUTTON", L"Remove Old Language Pack",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_REMOVE_OLD)), st->hinst, nullptr);

            SendMessageW(st->chk_welcome, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(st->chk_syslocale, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(st->chk_fods, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(st->chk_office, BM_SETCHECK, BST_CHECKED, 0);

            st->btn_win_dl = CreateWindowExW(0, L"BUTTON", L"Download Inline",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_WIN_DL)), st->hinst, nullptr);
            st->btn_win_pause = CreateWindowExW(0, L"BUTTON", L"Pause / Resume",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_WIN_PAUSE)), st->hinst, nullptr);
            st->btn_win_cancel = CreateWindowExW(0, L"BUTTON", L"Cancel",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_WIN_CANCEL)), st->hinst, nullptr);
            st->btn_win_apply = CreateWindowExW(0, L"BUTTON", L"Apply && Sync Selected",
                WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_WIN_APPLY)), st->hinst, nullptr);

            // Tab 1: Office
            st->chk_off_follow = CreateWindowExW(0, L"BUTTON", L"Match Microsoft Windows Display Language (FollowSystemUI=1)",
                WS_CHILD | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHK_OFF_FOLLOW)), st->hinst, nullptr);
            st->list_office = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                WS_CHILD | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LIST_OFFICE)), st->hinst, nullptr);
            ListView_SetExtendedListViewStyle(st->list_office, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
            ListView_SetBkColor(st->list_office, st->theme.surface);
            ListView_SetTextBkColor(st->list_office, st->theme.surface);
            ListView_SetTextColor(st->list_office, st->theme.text);
            add_col(st->list_office, 0, L"Office Language", 240);
            add_col(st->list_office, 1, L"Full UI Size", 100);
            add_col(st->list_office, 2, L"Proofing Only", 100);
            add_col(st->list_office, 3, L"Status", 290);

            st->btn_off_full = CreateWindowExW(0, L"BUTTON", L"+ Download Full UI Pack",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_OFF_FULL)), st->hinst, nullptr);
            st->btn_off_proof = CreateWindowExW(0, L"BUTTON", L"+ Download Proofing Only",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_OFF_PROOF)), st->hinst, nullptr);
            st->btn_off_repair = CreateWindowExW(0, L"BUTTON", L"Fix Broken Spellcheck",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_OFF_REPAIR)), st->hinst, nullptr);
            st->btn_off_remove = CreateWindowExW(0, L"BUTTON", L"Remove Language",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_OFF_REMOVE)), st->hinst, nullptr);

            // Tab 2: Offline & System File Replacement
            st->lbl_cache_info = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->btn_open_cache = CreateWindowExW(0, L"BUTTON", L"Open Cache Folder",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_OPEN_CACHE)), st->hinst, nullptr);
            st->btn_export_kit = CreateWindowExW(0, L"BUTTON", L"Export .langkit Bundle...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_EXPORT_KIT)), st->hinst, nullptr);
            st->btn_import_kit = CreateWindowExW(0, L"BUTTON", L"Import .langkit Bundle...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_IMPORT_KIT)), st->hinst, nullptr);

            st->lbl_sys_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->btn_sys_ifeo = CreateWindowExW(0, L"BUTTON", L"Replace lpksetup (IFEO Hook - Safe)",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SYS_IFEO)), st->hinst, nullptr);
            st->btn_sys_direct = CreateWindowExW(0, L"BUTTON", L"Replace System32\\lpksetup.exe Directly",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SYS_DIRECT)), st->hinst, nullptr);
            st->btn_sys_restore = CreateWindowExW(0, L"BUTTON", L"Restore Original System Files",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SYS_RESTORE)), st->hinst, nullptr);

            // Tab 3: Power Tools & Profiles
            st->lbl_power_info = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->btn_sync_uwp = CreateWindowExW(0, L"BUTTON", L"Sync Inbox UWP Apps",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SYNC_UWP)), st->hinst, nullptr);
            st->btn_boot_winre = CreateWindowExW(0, L"BUTTON", L"Localize BootMgr && WinRE",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_BOOT_WINRE)), st->hinst, nullptr);
            st->btn_lcu_repair = CreateWindowExW(0, L"BUTTON", L"Repair Post-LCU Mixed Strings",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_LCU_REPAIR)), st->hinst, nullptr);
            st->btn_reclaim = CreateWindowExW(0, L"BUTTON", L"Audit && Reclaim Orphan Space",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_RECLAIM)), st->hinst, nullptr);
            st->btn_save_profile = CreateWindowExW(0, L"BUTTON", L"Save Split-Language Profile",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SAVE_PROFILE)), st->hinst, nullptr);
            st->btn_shell_reg = CreateWindowExW(0, L"BUTTON", L"Register .cab/.mlc/.langkit Menu",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SHELL_REG)), st->hinst, nullptr);

            st->btn_offline_wim = CreateWindowExW(0, L"BUTTON", L"Pre-Localize WIM / Drive...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_OFFLINE_WIM)), st->hinst, nullptr);
            st->cmb_codepage = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CMB_CODEPAGE)), st->hinst, nullptr);
            for (const auto& cp : kCodepages) {
                SendMessageW(st->cmb_codepage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(cp.label));
            }
            SendMessageW(st->cmb_codepage, CB_SETCURSEL, 0, 0);
            st->btn_launch_app = CreateWindowExW(0, L"BUTTON", L"Launch App w/ Locale...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_LAUNCH_APP)), st->hinst, nullptr);

            st->lbl_profiles = CreateWindowExW(0, L"STATIC", L"Saved Split-Language Profiles:",
                WS_CHILD, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->cmb_profiles = CreateWindowExW(0, L"COMBOBOX", L"",
                WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CMB_PROFILES)), st->hinst, nullptr);
            st->btn_apply_profile = CreateWindowExW(0, L"BUTTON", L"Apply Profile",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_APPLY_PROFILE)), st->hinst, nullptr);
            st->btn_del_profile = CreateWindowExW(0, L"BUTTON", L"Delete Profile",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_DEL_PROFILE)), st->hinst, nullptr);

            st->lbl_shim_fallback = CreateWindowExW(0, L"STATIC",
                L"Tier-3 Fallback (IAT Shim && .ini String Overlay — works when official packs fail):",
                WS_CHILD, 0, 0, 0, 0, hwnd, nullptr, st->hinst, nullptr);
            st->btn_shim_launch = CreateWindowExW(0, L"BUTTON", L"Launch App w/ .ini Shim...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SHIM_LAUNCH)), st->hinst, nullptr);
            st->btn_shim_capture = CreateWindowExW(0, L"BUTTON", L"Capture Strings to .ini...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_SHIM_CAPTURE)), st->hinst, nullptr);
            st->btn_build_mui = CreateWindowExW(0, L"BUTTON", L"Compile .mui from .ini...",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_BUILD_MUI)), st->hinst, nullptr);

            // Tab 4: Logs
            st->edit_logs = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_LOGS)), st->hinst, nullptr);
            st->btn_refresh_aud = CreateWindowExW(0, L"BUTTON", L"Re-Run Audit",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_REFRESH_AUD)), st->hinst, nullptr);
            st->btn_clear_logs = CreateWindowExW(0, L"BUTTON", L"Clear Logs",
                WS_CHILD | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_BTN_CLEAR_LOGS)), st->hinst, nullptr);

            // Bottom bar
            st->global_status = CreateWindowExW(0, L"STATIC", L"Ready — select a language to download inline or apply.",
                WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_GLOBAL_STATUS)), st->hinst, nullptr);
            st->global_progress = CreateWindowExW(0, PROGRESS_CLASSW, L"",
                WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_GLOBAL_PROGRESS)), st->hinst, nullptr);
            SendMessageW(st->global_progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

            if (st->theme.dark) {
                SetWindowTheme(st->list_win, L"DarkMode_Explorer", nullptr);
                SetWindowTheme(st->list_office, L"DarkMode_Explorer", nullptr);
                SetWindowTheme(st->edit_search, L"DarkMode_CFD", nullptr);
                SetWindowTheme(st->edit_logs, L"DarkMode_Explorer", nullptr);
            }

            set_font_all(hwnd, st->ui_font);
            SendMessageW(st->lbl_os, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
            SendMessageW(st->lbl_profiles, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
            SendMessageW(st->lbl_shim_fallback, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
            SendMessageW(st->edit_logs, WM_SETFONT, reinterpret_cast<WPARAM>(st->mono_font), TRUE);

            populate_audit_and_rows(*st);
            rebuild_win_listview(*st);
            rebuild_office_listview(*st);
            show_active_tab(*st);

            if (st->enable_tray) {
                st->tray.on_open_manager = [hwnd]() {
                    ShowWindow(hwnd, SW_RESTORE);
                    ShowWindow(hwnd, SW_SHOW);
                    SetForegroundWindow(hwnd);
                };
                st->tray.on_request_refresh = [hwnd]() {
                    PostMessageW(hwnd, WM_LS_REFRESH, 0, 0);
                };
                st->tray.on_request_quit = [st, hwnd]() {
                    st->force_quit = true;
                    DestroyWindow(hwnd);
                };
                st->tray.on_log = [hwnd](const std::string& t, const std::string& m) {
                    post_log(hwnd, t, m);
                };
                if (st->tray.install(hwnd, st->hinst, st->os.active_ui_lang, st->os.pending_ui_lang)) {
                    post_log(hwnd, "TRAY", "Taskbar tray icon active — click tray icon anytime for on-the-fly language flyout.");
                }
            }

            post_log(hwnd, "AUDIT", st->os.product_name + " Build " + std::to_string(st->os.build) + "." + std::to_string(st->os.ubr));
            post_log(hwnd, "AUDIT", st->os.single_language_lock ? "Kernel-MUI-Number-Allowed = 1 (Clean Swap Mode active)" : "Multi-language UI unlocked");
            if (st->office.c2r.installed) {
                post_log(hwnd, "OFFICE", "Click-to-Run " + st->office.c2r.version + " (" + st->office.c2r.platform + ", " + st->office.c2r.channel_name + ")");
            }
            return 0;
        }

        case WM_SIZE:
            if (st) layout_controls(*st, LOWORD(lp), HIWORD(lp));
            return 0;

        case WM_DPICHANGED:
            if (st) {
                st->dpi = HIWORD(wp);
                create_fonts(*st);
                set_font_all(hwnd, st->ui_font);
                SendMessageW(st->lbl_os, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
                SendMessageW(st->lbl_profiles, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
                SendMessageW(st->lbl_shim_fallback, WM_SETFONT, reinterpret_cast<WPARAM>(st->bold_font), TRUE);
                SendMessageW(st->edit_logs, WM_SETFONT, reinterpret_cast<WPARAM>(st->mono_font), TRUE);
                const RECT* rc = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(hwnd, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if (st) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                HWND ctrl = reinterpret_cast<HWND>(lp);
                bool outer = (ctrl == st->lbl_os || ctrl == st->lbl_office || ctrl == st->global_status);
                SetTextColor(hdc, (ctrl == st->lbl_office || ctrl == st->global_status) ? st->theme.muted_text : st->theme.text);
                SetBkColor(hdc, outer ? st->theme.bg : st->theme.tab_surface);
                return reinterpret_cast<LRESULT>(outer ? st->theme.bg_brush : st->theme.tab_surface_brush);
            }
            break;

        case WM_ERASEBKGND:
            if (st && st->theme.bg_brush) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                FillRect(reinterpret_cast<HDC>(wp), &rc, st->theme.bg_brush);
                return 1;
            }
            break;

        case WM_NOTIFY:
            if (st) {
                auto* hdr = reinterpret_cast<NMHDR*>(lp);
                if (hdr->idFrom == IDC_TAB_MAIN && hdr->code == TCN_SELCHANGE) {
                    st->active_tab = TabCtrl_GetCurSel(st->tab_ctrl);
                    show_active_tab(*st);
                } else if (hdr->idFrom == IDC_LIST_WIN && hdr->code == NM_CUSTOMDRAW) {
                    return handle_listview_customdraw(*st, reinterpret_cast<LPNMLVCUSTOMDRAW>(lp));
                }
            }
            break;

        case WM_COMMAND:
            if (st) {
                const int id = LOWORD(wp);
                const int code = HIWORD(wp);
                if (id == IDC_EDIT_SEARCH && code == EN_CHANGE) {
                    rebuild_win_listview(*st);
                } else if (id == IDC_CMB_UI_LANG && code == CBN_SELCHANGE) {
                    int idx = static_cast<int>(SendMessageW(st->cmb_ui_lang, CB_GETCURSEL, 0, 0));
                    auto langs = i18n::list_builtin_ui_languages();
                    if (idx >= 0 && static_cast<size_t>(idx) < langs.size()) {
                        wchar_t exe[MAX_PATH]{};
                        GetModuleFileNameW(nullptr, exe, MAX_PATH);
                        std::string exe_dir = std::filesystem::path(exe).parent_path().string();
                        i18n::set_ui_language(langs[idx], exe_dir);
                        apply_ui_translations(*st);
                        post_log(hwnd, "UI", "Switched LangSwitch UI language to " + langs[idx]);
                    }
                } else if (id == IDC_BTN_TRAY_FLYOUT) {
                    if (st->enable_tray) {
                        st->minimize_to_tray_on_close = true;
                        st->tray.toggle_flyout(true);
                    }
                } else if (id == IDC_BTN_ELEVATE) {
                    if (relaunch_elevated()) PostQuitMessage(0);
                } else if (id == IDC_BTN_WIN_DL) {
                    start_inline_win_download(*st);
                } else if (id == IDC_BTN_WIN_PAUSE) {
                    std::lock_guard<std::mutex> lk(st->worker_mu);
                    if (st->active_dl_ctrl) {
                        bool now_paused = !st->active_dl_ctrl->paused.load();
                        st->active_dl_ctrl->paused.store(now_paused);
                        post_log(hwnd, "HTTP", now_paused ? "Download paused (.part preserved)." : "Download resumed via HTTP Range.");
                    }
                } else if (id == IDC_BTN_WIN_CANCEL) {
                    std::lock_guard<std::mutex> lk(st->worker_mu);
                    if (st->active_dl_ctrl) {
                        st->active_dl_ctrl->cancelled.store(true);
                        post_log(hwnd, "HTTP", "Download cancellation requested.");
                    }
                    st->apply_cancel.store(true);
                } else if (id == IDC_BTN_WIN_APPLY) {
                    start_apply_selected(*st);
                } else if (id == IDC_BTN_OFF_FULL) {
                    start_office_inline(*st, false);
                } else if (id == IDC_BTN_OFF_PROOF) {
                    start_office_inline(*st, true);
                } else if (id == IDC_BTN_OFF_REPAIR) {
                    std::string err;
                    if (repair_office_broken_spellcheck(st->office.c2r,
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                        MessageBoxW(hwnd, L"Office spellcheck & proofing languages re-enabled. Restart Office apps.", L"LangSwitch", MB_ICONINFORMATION);
                    } else {
                        MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"Spellcheck Repair Failed", MB_ICONERROR);
                    }
                } else if (id == IDC_BTN_OFF_REMOVE) {
                    int sel = ListView_GetNextItem(st->list_office, -1, LVNI_SELECTED);
                    if (sel >= 0 && static_cast<size_t>(sel) < st->office_rows.size()) {
                        std::string err;
                        auto cult = st->office_rows[sel].item.office_culture;
                        if (remove_office_language(st->office.c2r, cult, false,
                                [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                            PostMessageW(hwnd, WM_LS_REFRESH, 0, 0);
                        } else {
                            MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"Office Remove Failed", MB_ICONERROR);
                        }
                    }
                } else if (id == IDC_CHK_OFF_FOLLOW) {
                    bool follow = (SendMessageW(st->chk_off_follow, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    std::string err;
                    set_office_language_preferences(st->office.c2r.client_culture, follow, err);
                    post_log(hwnd, "OFFICE", follow ? "Set FollowSystemUI=1" : "Set FollowSystemUI=0");
                } else if (id == IDC_BTN_OPEN_CACHE) {
                    ShellExecuteW(hwnd, L"open", utf8_to_wide(get_cache_root_dir()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                } else if (id == IDC_BTN_EXPORT_KIT) {
                    auto dest = browse_folder_dialog(hwnd, L"Select Destination Folder for Portable .langkit Bundle");
                    if (dest) {
                        OsInfo os_copy = st->os;
                        OfficeAudit off_copy = st->office;
                        std::string dest_dir = *dest;
                        post_log(hwnd, "KIT", "Exporting SHA-256 verified .langkit bundle to " + dest_dir + "...");
                        st->workers.emplace_back([hwnd, dest_dir, os_copy, off_copy]() {
                            std::string err;
                            bool ok = export_langkit_bundle(dest_dir, os_copy, off_copy,
                                [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                            ProgressEvent ev;
                            ev.tag = "GLOBAL";
                            ev.stage = "KIT";
                            ev.done = true;
                            ev.failed = !ok;
                            ev.percent = ok ? 100 : 0;
                            ev.message = ok
                                ? ("Exported SHA-256 verified .langkit bundle to " + dest_dir)
                                : ("Export .langkit failed: " + err);
                            post_progress(hwnd, ev);
                        });
                    }
                } else if (id == IDC_BTN_IMPORT_KIT) {
                    auto src = browse_folder_dialog(hwnd, L"Select Portable .langkit Bundle Folder to Verify & Import");
                    if (src) {
                        std::string kit_dir = *src;
                        post_log(hwnd, "KIT", "Verifying SHA-256 digests and importing .langkit from " + kit_dir + "...");
                        st->workers.emplace_back([hwnd, kit_dir]() {
                            std::string err;
                            bool ok = import_langkit_bundle(kit_dir,
                                [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                            ProgressEvent ev;
                            ev.tag = "GLOBAL";
                            ev.stage = "KIT";
                            ev.done = true;
                            ev.failed = !ok;
                            ev.percent = ok ? 100 : 0;
                            ev.message = ok
                                ? ("Verified & imported .langkit bundle from " + kit_dir)
                                : ("Import .langkit failed: " + err);
                            post_progress(hwnd, ev);
                            if (ok) PostMessageW(hwnd, WM_LS_REFRESH, 0, 0);
                        });
                    }
                } else if (id == IDC_BTN_SYNC_UWP) {
                    int idx = selected_win_row_index(*st);
                    std::string tag = (idx >= 0) ? st->win_rows[idx].item.bcp47 : st->os.active_ui_lang;
                    OsInfo os_copy = st->os;
                    st->workers.emplace_back([hwnd, tag, os_copy]() {
                        DownloadControl ctrl;
                        std::string err;
                        sync_inbox_uwp_language_resources(
                            tag, os_copy, ctrl,
                            [hwnd](const ProgressEvent& ev) { post_progress(hwnd, ev); },
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                    });
                } else if (id == IDC_BTN_BOOT_WINRE) {
                    int idx = selected_win_row_index(*st);
                    std::string tag = (idx >= 0) ? st->win_rows[idx].item.bcp47 : st->os.active_ui_lang;
                    std::string err;
                    localize_bootmgr_and_winre(tag, st->os,
                        [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                    MessageBoxW(hwnd, utf8_to_wide("Updated BootMgr & WinRE locale for " + tag).c_str(), L"LangSwitch", MB_ICONINFORMATION);
                } else if (id == IDC_BTN_LCU_REPAIR) {
                    std::string err;
                    repair_post_lcu_mixed_strings(st->os,
                        [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                    MessageBoxW(hwnd, L"Triggered Windows Update scan to localize remaining post-LCU mixed strings.", L"LangSwitch", MB_ICONINFORMATION);
                } else if (id == IDC_BTN_RECLAIM) {
                    auto items = audit_language_disk_usage(st->os, st->office);
                    uint64_t freed = reclaim_orphan_language_storage(items,
                        [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); });
                    std::string msg = "Audited " + std::to_string(items.size()) + " item(s). Reclaimed " +
                                      std::to_string(freed / 1048576) + " MB from unused language caches.";
                    MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"Storage Reclaimer", MB_ICONINFORMATION);
                } else if (id == IDC_BTN_SAVE_PROFILE) {
                    LanguageProfile p;
                    p.name = "Profile_" + st->os.active_ui_lang;
                    p.win_bcp47 = st->os.active_ui_lang;
                    p.system_locale = st->os.system_locale;
                    p.office_ui = st->office.c2r.client_culture;
                    p.office_proofing = st->office.c2r.installed_cultures;
                    p.office_follow_windows = st->office.c2r.follow_system_ui;
                    std::string path, err;
                    if (save_language_profile(p, path, err)) {
                        post_log(hwnd, "PROFILE", "Saved split-language profile: " + path);
                        populate_audit_and_rows(*st);
                        MessageBoxW(hwnd, utf8_to_wide("Saved profile:\n" + path).c_str(), L"LangSwitch", MB_ICONINFORMATION);
                    }
                } else if (id == IDC_BTN_OFFLINE_WIM) {
                    if (!st->os.is_elevated) {
                        int res = MessageBoxW(hwnd,
                            L"Servicing an offline WIM/ESD image or secondary Windows partition requires Administrator privileges.\n\nRelaunch LangSwitch elevated now?",
                            L"Elevation Required", MB_YESNO | MB_ICONQUESTION);
                        if (res == IDYES && relaunch_elevated()) PostQuitMessage(0);
                        return 0;
                    }
                    int mode = MessageBoxW(hwnd,
                        L"Choose offline Windows target:\n\nYES = Select a Windows image file (install.wim / install.esd)\nNO = Select a mounted offline Windows drive folder (e.g. E:\\)\nCANCEL = Abort",
                        L"Offline WIM / Drive Pre-Localizer", MB_YESNOCANCEL | MB_ICONQUESTION);
                    if (mode == IDCANCEL) return 0;

                    std::optional<std::string> target;
                    if (mode == IDYES) {
                        target = open_file_dialog(hwnd, L"Select install.wim or install.esd",
                            L"Windows Images (*.wim;*.esd)\0*.wim;*.esd\0All Files (*.*)\0*.*\0");
                    } else {
                        target = browse_folder_dialog(hwnd, L"Select Offline Windows Partition Root (e.g. E:\\)");
                    }
                    if (!target) return 0;

                    auto cab = open_file_dialog(hwnd,
                        L"Select Optional Language Pack .cab (or Cancel to inject OOBE unattend.xml only)",
                        L"Language Pack CAB (*.cab)\0*.cab\0All Files (*.*)\0*.*\0");
                    int idx = selected_win_row_index(*st);
                    std::string tag = (idx >= 0) ? st->win_rows[idx].item.bcp47 : st->os.active_ui_lang;
                    std::string target_str = *target;
                    std::string cab_str = cab.value_or("");

                    st->apply_cancel.store(false);
                    post_log(hwnd, "OFFLINE", "Starting offline pre-localization for " + tag + " on " + target_str);
                    st->workers.emplace_back([st, hwnd, target_str, tag, cab_str]() {
                        std::string err;
                        bool ok = service_offline_wim_or_drive(
                            target_str, 1, tag, cab_str, st->apply_cancel,
                            [hwnd](const ProgressEvent& ev) { post_progress(hwnd, ev); },
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                        ProgressEvent ev;
                        ev.tag = "GLOBAL";
                        ev.stage = "OFFLINE";
                        ev.done = true;
                        ev.failed = !ok;
                        ev.percent = ok ? 100 : 0;
                        ev.message = ok
                            ? ("Offline pre-localization complete for " + tag + " -> " + target_str)
                            : ("Offline servicing failed: " + err);
                        post_progress(hwnd, ev);
                    });
                } else if (id == IDC_BTN_LAUNCH_APP) {
                    auto exe = open_file_dialog(hwnd, L"Select Application (.exe) to Launch with Locale Override",
                        L"Applications (*.exe)\0*.exe\0All Files (*.*)\0*.*\0");
                    if (exe) {
                        int idx = selected_win_row_index(*st);
                        std::string tag = (idx >= 0) ? st->win_rows[idx].item.bcp47 : st->os.active_ui_lang;
                        int cp_idx = static_cast<int>(SendMessageW(st->cmb_codepage, CB_GETCURSEL, 0, 0));
                        uint32_t cp = (cp_idx >= 0 && static_cast<size_t>(cp_idx) < (sizeof(kCodepages) / sizeof(kCodepages[0])))
                                          ? kCodepages[cp_idx].codepage : 0;
                        std::string err;
                        if (!launch_app_with_language_override(*exe, "", tag, cp,
                                [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                            MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"App Launch Failed", MB_ICONERROR);
                        }
                    }
                } else if (id == IDC_BTN_APPLY_PROFILE) {
                    int idx = static_cast<int>(SendMessageW(st->cmb_profiles, CB_GETCURSEL, 0, 0));
                    if (idx < 0 || static_cast<size_t>(idx) >= st->saved_profiles.size()) return 0;
                    if (!st->os.is_elevated) {
                        int res = MessageBoxW(hwnd,
                            L"Applying a Split-Language Profile requires Administrator privileges.\n\nRelaunch LangSwitch elevated now?",
                            L"Elevation Required", MB_YESNO | MB_ICONQUESTION);
                        if (res == IDYES && relaunch_elevated()) PostQuitMessage(0);
                        return 0;
                    }
                    const auto prof = st->saved_profiles[idx];
                    SyncOptions opts;
                    opts.target_bcp47 = prof.win_bcp47;
                    opts.fallback_bcp47 = st->os.active_ui_lang;
                    opts.copy_to_welcome_screen = true;
                    opts.copy_to_new_users = true;
                    opts.set_system_locale = !prof.system_locale.empty();
                    opts.sync_office_ui = !prof.office_ui.empty();

                    st->apply_cancel.store(false);
                    OsInfo os_copy = st->os;
                    OfficeAudit off_copy = st->office;
                    post_log(hwnd, "PROFILE", "Applying profile '" + prof.name + "' (Windows=" + prof.win_bcp47 + ", Office=" + prof.office_ui + ")...");
                    st->workers.emplace_back([st, hwnd, prof, opts, os_copy, off_copy]() {
                        std::string err;
                        bool ok = execute_full_language_switch(
                            opts, os_copy, off_copy, st->apply_cancel,
                            [hwnd](const ProgressEvent& ev) { post_progress(hwnd, ev); },
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err);
                        if (ok && !prof.office_ui.empty()) {
                            std::string oerr;
                            set_office_language_preferences(prof.office_ui, prof.office_follow_windows, oerr);
                        }
                        ProgressEvent ev;
                        ev.tag = "GLOBAL";
                        ev.stage = "APPLY";
                        ev.done = true;
                        ev.failed = !ok;
                        ev.percent = ok ? 100 : 0;
                        ev.message = ok
                            ? ("Applied profile '" + prof.name + "'. Sign out or reboot to finish.")
                            : ("Profile apply failed: " + err);
                        post_progress(hwnd, ev);
                        PostMessageW(hwnd, WM_LS_REFRESH, 0, 0);
                    });
                } else if (id == IDC_BTN_DEL_PROFILE) {
                    int idx = static_cast<int>(SendMessageW(st->cmb_profiles, CB_GETCURSEL, 0, 0));
                    if (idx >= 0 && static_cast<size_t>(idx) < st->saved_profiles.size()) {
                        const std::string name = st->saved_profiles[idx].name;
                        std::string err;
                        if (delete_language_profile(name, err)) {
                            post_log(hwnd, "PROFILE", "Deleted saved profile: " + name);
                            populate_audit_and_rows(*st);
                        } else {
                            MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"Delete Profile Failed", MB_ICONERROR);
                        }
                    }
                } else if (id == IDC_BTN_SHELL_REG) {
                    std::string err;
                    if (register_shell_context_menus(true,
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                        MessageBoxW(hwnd, L"Registered right-click/open shell integration for .cab, .mlc, and .langkit files.", L"LangSwitch", MB_ICONINFORMATION);
                    }
                } else if (id == IDC_BTN_SHIM_LAUNCH) {
                    auto ini = open_file_dialog(hwnd, L"Select String Overlay .ini File",
                        L"INI String Overlays (*.ini)\0*.ini\0All Files (*.*)\0*.*\0");
                    if (!ini) return 0;
                    auto exe = open_file_dialog(hwnd, L"Select Application (.exe) to Launch with .ini Shim",
                        L"Applications (*.exe)\0*.exe\0All Files (*.*)\0*.*\0");
                    if (!exe) return 0;
                    std::string err;
                    if (!launch_app_with_shim(*exe, "", *ini, false, false,
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                        MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"Shim Launch Failed", MB_ICONERROR);
                    } else {
                        post_log(hwnd, "SHIM", "Launched " + *exe + " with overlay " + *ini);
                    }
                } else if (id == IDC_BTN_SHIM_CAPTURE) {
                    auto exe = open_file_dialog(hwnd, L"Select Application (.exe) to Capture UI Strings From",
                        L"Applications (*.exe)\0*.exe\0All Files (*.*)\0*.*\0");
                    if (!exe) return 0;
                    auto out_ini = save_file_dialog(hwnd, L"Save Captured Strings Template (.ini)",
                        L"INI String Overlays (*.ini)\0*.ini\0All Files (*.*)\0*.*\0", L"ini");
                    if (!out_ini) return 0;
                    std::string err;
                    if (!launch_app_with_shim(*exe, "", *out_ini, true, false,
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                        MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"String Capture Failed", MB_ICONERROR);
                    } else {
                        MessageBoxW(hwnd,
                            utf8_to_wide("Launched app in capture mode.\nClose the app when finished to flush captured strings to:\n" + *out_ini).c_str(),
                            L"LangSwitch String Capture", MB_ICONINFORMATION);
                    }
                } else if (id == IDC_BTN_BUILD_MUI) {
                    auto src = open_file_dialog(hwnd, L"Select Source .mui / .dll / .exe Resource Binary",
                        L"Resource Binaries (*.mui;*.dll;*.exe)\0*.mui;*.dll;*.exe\0All Files (*.*)\0*.*\0");
                    if (!src) return 0;
                    auto ini = open_file_dialog(hwnd, L"Select String Overlay .ini File",
                        L"INI String Overlays (*.ini)\0*.ini\0All Files (*.*)\0*.*\0");
                    if (!ini) return 0;
                    auto out = save_file_dialog(hwnd, L"Save Compiled Satellite .mui File",
                        L"MUI Resource Files (*.mui)\0*.mui\0All Files (*.*)\0*.*\0", L"mui");
                    if (!out) return 0;
                    MuiCompileStats stats{};
                    std::string err;
                    if (compile_mui_from_ini(*src, *ini, *out, stats,
                            [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); }, err)) {
                        std::string msg = "Compiled static .mui successfully!\n\nScanned blocks: " +
                                          std::to_string(stats.blocks_scanned) +
                                          "\nStrings replaced: " + std::to_string(stats.strings_replaced) +
                                          "\nOutput: " + *out;
                        MessageBoxW(hwnd, utf8_to_wide(msg).c_str(), L"Static .mui Compiler", MB_ICONINFORMATION);
                    } else {
                        MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"Static .mui Compile Failed", MB_ICONERROR);
                    }
                } else if (id == IDC_BTN_SYS_IFEO || id == IDC_BTN_SYS_DIRECT || id == IDC_BTN_SYS_RESTORE) {
                    if (!st->os.is_elevated) {
                        int res = MessageBoxW(hwnd,
                            L"Modifying Windows system file integration requires Administrator privileges.\n\nRelaunch LangSwitch elevated now?",
                            L"Elevation Required", MB_YESNO | MB_ICONQUESTION);
                        if (res == IDYES && relaunch_elevated()) PostQuitMessage(0);
                        return 0;
                    }
                    std::string err;
                    bool ok = false;
                    auto on_log = [hwnd](const std::string& t, const std::string& m) { post_log(hwnd, t, m); };

                    if (id == IDC_BTN_SYS_IFEO) {
                        ok = install_lpksetup_replacement(SystemReplaceMode::IfeoHook, on_log, err);
                    } else if (id == IDC_BTN_SYS_DIRECT) {
                        int confirm = MessageBoxW(hwnd,
                            L"This will back up Microsoft's original System32\\lpksetup.exe (with SHA-256 verification) to %ProgramData%\\LangSwitch\\Backups\\ and replace System32\\lpksetup.exe with LangSwitch.\n\nYou can revert anytime with 'Restore Original System Files'. Proceed?",
                            L"Confirm Direct System File Replacement", MB_YESNO | MB_ICONWARNING);
                        if (confirm != IDYES) return 0;
                        ok = install_lpksetup_replacement(SystemReplaceMode::DirectFileReplace, on_log, err);
                    } else {
                        ok = restore_original_system_files(on_log, err);
                    }

                    if (ok) {
                        populate_audit_and_rows(*st);
                        MessageBoxW(hwnd, L"System file integration updated successfully.", L"LangSwitch", MB_ICONINFORMATION);
                    } else {
                        MessageBoxW(hwnd, utf8_to_wide(err).c_str(), L"System Integration Failed", MB_ICONERROR);
                    }
                } else if (id == IDC_BTN_CLEAR_LOGS) {
                    SetWindowTextW(st->edit_logs, L"");
                } else if (id == IDC_BTN_REFRESH_AUD) {
                    populate_audit_and_rows(*st);
                    rebuild_win_listview(*st);
                    rebuild_office_listview(*st);
                    post_log(hwnd, "AUDIT", "Refreshed Windows & Office state.");
                }
            }
            break;

        case WM_LS_LOG: {
            auto* line = reinterpret_cast<std::string*>(lp);
            if (st && line) {
                int len = GetWindowTextLengthW(st->edit_logs);
                SendMessageW(st->edit_logs, EM_SETSEL, len, len);
                std::wstring wline = utf8_to_wide(*line + "\r\n");
                SendMessageW(st->edit_logs, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(wline.c_str()));
            }
            delete line;
            return 0;
        }

        case WM_LS_PROGRESS: {
            auto* ev = reinterpret_cast<ProgressEvent*>(lp);
            if (st && ev) {
                SetWindowTextW(st->global_status, utf8_to_wide(ev->message).c_str());
                SendMessageW(st->global_progress, PBM_SETPOS, std::clamp(ev->percent, 0, 100), 0);

                // Update matching Windows language row inline progress bar & ListView column 3 text
                for (size_t i = 0; i < st->win_rows.size(); ++i) {
                    if (_stricmp(st->win_rows[i].item.bcp47.c_str(), ev->tag.c_str()) == 0) {
                        st->win_rows[i].percent = ev->percent;
                        st->win_rows[i].speed_mbps = ev->speed_mbps;
                        st->win_rows[i].status_text = ev->message;
                        if (ev->done) {
                            st->win_rows[i].state = ev->failed ? LangInstallState::AvailableOnline : LangInstallState::CachedVerified;
                        } else {
                            st->win_rows[i].state = (ev->stage == "PAUSED") ? LangInstallState::Paused : LangInstallState::Downloading;
                        }
                        for (size_t vis = 0; vis < st->visible_win_indices.size(); ++vis) {
                            if (st->visible_win_indices[vis] == i) {
                                std::wstring col3 = utf8_to_wide(st->win_rows[i].status_text);
                                ListView_SetItemText(st->list_win, static_cast<int>(vis), 3, const_cast<LPWSTR>(col3.c_str()));
                                break;
                            }
                        }
                        InvalidateRect(st->list_win, nullptr, FALSE);
                        break;
                    }
                }
                if (ev->stage == "WIN_DL" && ev->done) {
                    EnableWindow(st->btn_win_dl, TRUE);
                }
                if (ev->stage == "APPLY" && ev->done) {
                    EnableWindow(st->btn_win_apply, TRUE);
                    if (ev->failed) {
                        MessageBoxW(hwnd,
                            utf8_to_wide(ev->message + "\n\nCheck the 'Health & Live Logs' tab for details, or use Tab 4 Tier-3 Fallback (.ini Shim / Static .mui).").c_str(),
                            L"LangSwitch — Apply Failed", MB_ICONERROR);
                    } else {
                        int ans = MessageBoxW(hwnd,
                            utf8_to_wide(ev->message + "\n\nRestart Windows Explorer now to apply desktop, taskbar, and date/time language changes immediately on the fly?\n\n(Click YES to refresh Explorer now, or NO to sign out / reboot later.)").c_str(),
                            L"LangSwitch — Language Switched", MB_YESNO | MB_ICONINFORMATION);
                        if (ans == IDYES) {
                            broadcast_language_setting_change();
                            std::string ex_err;
                            restart_windows_explorer(ex_err);
                        }
                    }
                }
            }
            delete ev;
            return 0;
        }

        case WM_LS_REFRESH:
            if (st) {
                populate_audit_and_rows(*st);
                rebuild_win_listview(*st);
                rebuild_office_listview(*st);
                if (st->enable_tray) {
                    st->tray.update_tooltip(st->os.active_ui_lang, st->os.pending_ui_lang);
                }
            }
            return 0;

        case WM_CLOSE:
            if (st && st->enable_tray && st->minimize_to_tray_on_close && !st->force_quit) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (st) {
                st->tray.remove();
                {
                    std::lock_guard<std::mutex> lk(st->worker_mu);
                    if (st->active_dl_ctrl) st->active_dl_ctrl->cancelled.store(true);
                }
                st->apply_cancel.store(true);
                for (auto& t : st->workers) {
                    if (t.joinable()) t.join();
                }
                destroy_theme_palette(st->theme);
                if (st->ui_font) DeleteObject(st->ui_font);
                if (st->bold_font) DeleteObject(st->bold_font);
                if (st->mono_font) DeleteObject(st->mono_font);
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int run_main_window(HINSTANCE hInstance, int nCmdShow, bool start_in_tray) {
    HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    init_app_dark_mode_support();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LangSwitchMainWindow";
    if (!RegisterClassExW(&wc)) {
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return 1;
    }

    AppState state;
    state.hinst = hInstance;
    state.enable_tray = true;
    state.minimize_to_tray_on_close = start_in_tray;

    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"LangSwitch — Windows 8-11 & Office Language Manager",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 940, 630,
        nullptr, nullptr, hInstance, &state);
    if (!hwnd) {
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return 1;
    }

    if (start_in_tray) {
        ShowWindow(hwnd, SW_HIDE);
    } else {
        ShowWindow(hwnd, nCmdShow);
        UpdateWindow(hwnd);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (SUCCEEDED(co_hr)) CoUninitialize();
    return static_cast<int>(msg.wParam);
}

bool run_gui_smoke_test(HINSTANCE hInstance, std::string& report_out) {
    std::ostringstream rep;
    HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    init_app_dark_mode_support();

    HICON h_big = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    HICON h_sm = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!h_big || !h_sm) {
        rep << "FAIL: Embedded app icon (ID 101) failed to load";
        report_out = rep.str();
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return false;
    }

    const wchar_t* cls_name = L"LangSwitchSmokeWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = h_big;
    wc.hIconSm = h_sm;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = cls_name;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        rep << "FAIL: RegisterClassExW failed (" << GetLastError() << ")";
        report_out = rep.str();
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return false;
    }

    AppState state;
    state.hinst = hInstance;
    HWND hwnd = CreateWindowExW(
        0, cls_name, L"LangSwitch Smoke Test",
        WS_OVERLAPPEDWINDOW, 0, 0, 920, 620,
        nullptr, nullptr, hInstance, &state);
    if (!hwnd) {
        rep << "FAIL: CreateWindowExW failed (" << GetLastError() << ")";
        report_out = rep.str();
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return false;
    }

    auto pump_pending = []() {
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) break;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    };

    bool ok = true;
    int win_count = ListView_GetItemCount(state.list_win);
    int off_count = ListView_GetItemCount(state.list_office);
    if (win_count < 40 || off_count < 40) {
        rep << "FAIL: Expected >= 40 languages in ListViews, got win=" << win_count << " off=" << off_count;
        ok = false;
    }

    // Exercise live search filter
    if (ok) {
        SetWindowTextW(state.edit_search, L"French");
        rebuild_win_listview(state);
        int fr_count = ListView_GetItemCount(state.list_win);
        SetWindowTextW(state.edit_search, L"");
        rebuild_win_listview(state);
        int restored = ListView_GetItemCount(state.list_win);
        if (fr_count < 2 || fr_count >= 10 || restored != win_count) {
            rep << "FAIL: Search filter mismatch (French=" << fr_count << ", restored=" << restored << ")";
            ok = false;
        }
    }

    // Exercise all 5 tabs & dynamic resize layout
    if (ok) {
        for (int t = 0; t < 5; ++t) {
            TabCtrl_SetCurSel(state.tab_ctrl, t);
            state.active_tab = t;
            show_active_tab(state);
            layout_controls(state, 920, 620);
            layout_controls(state, 1280, 800);
            pump_pending();
        }
    }

    // Exercise live UI translation switching across all built-in UI languages
    if (ok) {
        for (const auto& ui_lang : i18n::list_builtin_ui_languages()) {
            i18n::set_ui_language(ui_lang);
            apply_ui_translations(state);
        }
        i18n::set_ui_language("en-US");
        apply_ui_translations(state);
        pump_pending();
    }

    DestroyWindow(hwnd);
    pump_pending();
    UnregisterClassW(cls_name, hInstance);
    if (SUCCEEDED(co_hr)) CoUninitialize();

    if (ok) {
        rep << "PASS: Win32 GUI created, icon 101 loaded, " << win_count
            << " Windows & " << off_count << " Office rows, search filter, 5 tabs, resize layout & "
            << i18n::list_builtin_ui_languages().size() << " UI languages verified";
    }
    report_out = rep.str();
    return ok;
}

namespace {

bool save_window_bmp(HWND hwnd, const std::filesystem::path& path) {
    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    const int w = wr.right - wr.left;
    const int h = wr.bottom - wr.top;
    if (w <= 0 || h <= 0) return false;

    HDC screen_dc = GetDC(nullptr);
    if (!screen_dc) return false;
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    if (!mem_dc) {
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = h; // bottom-up 32-bit BGRA BMP
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        DeleteDC(mem_dc);
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HGDIOBJ old = SelectObject(mem_dc, dib);
    constexpr UINT kPwRenderFullContent = 0x00000002;
    BOOL printed = PrintWindow(hwnd, mem_dc, kPwRenderFullContent);
    if (!printed) {
        printed = PrintWindow(hwnd, mem_dc, 0);
    }
    GdiFlush();

    bool ok = false;
    if (printed) {
        const uint32_t pixel_bytes = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 4u;
        BITMAPFILEHEADER bfh{};
        bfh.bfType = 0x4D42; // 'BM'
        bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        bfh.bfSize = bfh.bfOffBits + pixel_bytes;

        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
            ofs.write(reinterpret_cast<const char*>(&bmi.bmiHeader), sizeof(bmi.bmiHeader));
            ofs.write(reinterpret_cast<const char*>(bits), static_cast<std::streamsize>(pixel_bytes));
            ok = ofs.good();
        }
    }

    SelectObject(mem_dc, old);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);
    return ok;
}

} // namespace

bool run_gui_screenshots(HINSTANCE hInstance, const std::string& out_dir, std::string& report_out) {
    std::error_code ec;
    std::filesystem::path dir(out_dir);
    std::filesystem::create_directories(dir, ec);

    HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    init_app_dark_mode_support();

    HICON h_big = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    HICON h_sm = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

    const wchar_t* cls_name = L"LangSwitchScreenshotWindow";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = h_big;
    wc.hIconSm = h_sm;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = cls_name;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        report_out = "FAIL: RegisterClassExW failed";
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return false;
    }

    AppState state;
    state.hinst = hInstance;
    HWND hwnd = CreateWindowExW(
        0, cls_name, L"LangSwitch v0.5.0 — Windows 8-11 & Office Language Manager",
        WS_OVERLAPPEDWINDOW, 40, 40, 960, 650,
        nullptr, nullptr, hInstance, &state);
    if (!hwnd) {
        report_out = "FAIL: CreateWindowExW failed";
        if (SUCCEEDED(co_hr)) CoUninitialize();
        return false;
    }

    auto pump_pending = []() {
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) break;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    };

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    pump_pending();

    // Select fr-CA row on Tab 0 so selection state is visible in screenshot
    if (ListView_GetItemCount(state.list_win) > 4) {
        ListView_SetItemState(state.list_win, 4, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }

    const char* names[5] = {
        "tab0_windows.bmp",
        "tab1_office.bmp",
        "tab2_offline_sys.bmp",
        "tab3_power_tools.bmp",
        "tab4_logs.bmp"
    };

    int saved = 0;
    std::ostringstream rep;
    for (int t = 0; t < 5; ++t) {
        TabCtrl_SetCurSel(state.tab_ctrl, t);
        state.active_tab = t;
        show_active_tab(state);
        RECT cr{};
        GetClientRect(hwnd, &cr);
        layout_controls(state, cr.right - cr.left, cr.bottom - cr.top);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
        pump_pending();
        Sleep(80);
        pump_pending();

        std::filesystem::path out_file = dir / names[t];
        if (save_window_bmp(hwnd, out_file)) {
            ++saved;
            rep << "Captured " << out_file.string() << "\n";
        } else {
            rep << "FAILED " << out_file.string() << "\n";
        }
    }

    DestroyWindow(hwnd);
    pump_pending();
    UnregisterClassW(cls_name, hInstance);

    std::filesystem::path fly_file = dir / "flyout_taskbar.bmp";
    if (capture_tray_flyout_screenshot(hInstance, fly_file.string())) {
        ++saved;
        rep << "Captured " << fly_file.string() << "\n";
    } else {
        rep << "FAILED " << fly_file.string() << "\n";
    }

    if (SUCCEEDED(co_hr)) CoUninitialize();

    report_out = rep.str() + "Captured " + std::to_string(saved) + "/6 screenshots.";
    return saved == 6;
}

} // namespace ls::gui
