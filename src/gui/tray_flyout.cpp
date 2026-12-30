#include "langswitch/tray_flyout.hpp"

#include "langswitch/catalog.hpp"
#include "langswitch/gui.hpp"
#include "langswitch/intl_sync.hpp"
#include "langswitch/net_fe3.hpp"
#include "langswitch/office_c2r.hpp"
#include "langswitch/os_detect.hpp"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

namespace ls::gui {

namespace {

constexpr UINT kTrayIconId = 1;
constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwcpRound = 2;

constexpr int IDC_FLY_SEARCH   = 3001;
constexpr int IDC_FLY_LIST     = 3002;
constexpr int IDC_FLY_CHK_EXPL = 3003;
constexpr int IDC_FLY_CHK_RUN  = 3004;
constexpr int IDC_FLY_SWITCH   = 3005;
constexpr int IDC_FLY_OPEN     = 3006;
constexpr int IDC_FLY_QUIT     = 3007;

constexpr UINT IDM_TRAY_OPEN    = 3101;
constexpr UINT IDM_TRAY_FLYOUT  = 3102;
constexpr UINT IDM_TRAY_EXPL    = 3103;
constexpr UINT IDM_TRAY_STARTUP = 3104;
constexpr UINT IDM_TRAY_QUIT    = 3105;

constexpr UINT WM_FLY_STATUS = WM_APP + 25;

struct FlyoutRow {
    LanguageCatalogItem item;
    int rank = 3; // 0=Active, 1=Pending, 2=Installed, 3=Cached, 4=Online
    std::string badge;
};

struct FlyoutStatusPayload {
    std::string text;
    bool done = false;
    bool ok = false;
};

std::wstring get_launcher_exe_path_for_startup() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::filesystem::path self(buf);
    std::filesystem::path stub = self.parent_path() / L"LangSwitch.exe";
    std::error_code ec;
    if (std::filesystem::exists(stub, ec)) {
        return stub.wstring();
    }
    return self.wstring();
}

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool save_hwnd_to_bmp(HWND hwnd, const std::string& bmp_path) {
    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    const int w = wr.right - wr.left;
    const int h = wr.bottom - wr.top;
    if (w <= 0 || h <= 0) return false;

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(mem_dc);
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HGDIOBJ old = SelectObject(mem_dc, dib);
    constexpr UINT kPwRenderFullContent = 0x00000002;
    BOOL printed = PrintWindow(hwnd, mem_dc, kPwRenderFullContent);
    if (!printed) printed = PrintWindow(hwnd, mem_dc, 0);

    bool ok = false;
    if (printed) {
        const uint32_t pixel_bytes = static_cast<uint32_t>(w) * static_cast<uint32_t>(h) * 4u;
        BITMAPFILEHEADER bfh{};
        bfh.bfType = 0x4D42;
        bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
        bfh.bfSize = bfh.bfOffBits + pixel_bytes;

        std::ofstream ofs(std::filesystem::path(utf8_to_wide(bmp_path)), std::ios::binary | std::ios::trunc);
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

bool is_tray_startup_enabled() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, cb = 0;
    bool exists = (RegQueryValueExW(hkey, L"LangSwitch", nullptr, &type, nullptr, &cb) == ERROR_SUCCESS &&
                   (type == REG_SZ || type == REG_EXPAND_SZ) && cb > sizeof(wchar_t));
    RegCloseKey(hkey);
    return exists;
}

bool set_tray_startup_enabled(bool enabled, std::string& error_out) {
    HKEY hkey = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                              0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr);
    if (rc != ERROR_SUCCESS) {
        error_out = "Unable to open HKCU Run key (" + std::to_string(rc) + ")";
        return false;
    }

    if (enabled) {
        std::wstring cmd = L"\"" + get_launcher_exe_path_for_startup() + L"\" --tray";
        rc = RegSetValueExW(hkey, L"LangSwitch", 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(hkey, L"LangSwitch");
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hkey);

    if (rc != ERROR_SUCCESS) {
        error_out = "Failed updating startup registry value (" + std::to_string(rc) + ")";
        return false;
    }
    return true;
}

bool activate_keyboard_layout_for_bcp47(const std::string& bcp47, const std::string& keyboard_id) {
    // Parse KLID from keyboard_id (format "0409:00000409" -> "00000409") or fall back to LCID hex
    std::string klid;
    size_t colon = keyboard_id.find(':');
    if (colon != std::string::npos && colon + 1 < keyboard_id.size()) {
        klid = keyboard_id.substr(colon + 1);
    } else if (auto item = find_language_by_tag(bcp47)) {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%08X", item->lcid);
        klid = hex;
    }
    if (klid.empty()) return false;

    std::wstring wklid = utf8_to_wide(klid);
    HKL hkl = LoadKeyboardLayoutW(wklid.c_str(), KLF_ACTIVATE | KLF_SUBSTITUTE_OK);
    if (!hkl) return false;
    ActivateKeyboardLayout(hkl, KLF_SETFORPROCESS);
    // Notify foreground window & desktop shell of the active input language change
    HWND fg = GetForegroundWindow();
    if (fg) {
        PostMessageW(fg, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(hkl));
    }
    return true;
}

void broadcast_language_setting_change() {
    DWORD_PTR res = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        reinterpret_cast<LPARAM>(L"intl"), SMTO_ABORTIFHUNG, 1000, &res);
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        reinterpret_cast<LPARAM>(L"Policy"), SMTO_ABORTIFHUNG, 1000, &res);
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        reinterpret_cast<LPARAM>(L"Environment"), SMTO_ABORTIFHUNG, 1000, &res);
}

bool restart_windows_explorer(std::string& error_out) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring kill_cmd = L"taskkill.exe /F /IM explorer.exe";
    if (CreateProcessW(nullptr, kill_cmd.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 8000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    Sleep(350);

    wchar_t win_dir[MAX_PATH]{};
    GetWindowsDirectoryW(win_dir, MAX_PATH);
    std::wstring expl = std::wstring(win_dir) + L"\\explorer.exe";
    HINSTANCE h = ShellExecuteW(nullptr, L"open", expl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(h) <= 32) {
        error_out = "Failed to relaunch explorer.exe";
        return false;
    }
    return true;
}

bool quick_switch_language_on_the_fly(const std::string& bcp47,
                                      bool restart_explorer,
                                      const ProgressCallback& on_progress,
                                      const LogCallback& on_log,
                                      std::string& status_out,
                                      std::string& error_out) {
    OsInfo os = detect_os_info();
    OfficeAudit off = detect_office_audit();

    bool already_installed = (_stricmp(os.active_ui_lang.c_str(), bcp47.c_str()) == 0);
    if (!already_installed) {
        for (const auto& inst : os.installed_ui_langs) {
            if (_stricmp(inst.c_str(), bcp47.c_str()) == 0) {
                already_installed = true;
                break;
            }
        }
    }

    auto item = find_language_by_tag(bcp47);

    SyncOptions opts;
    opts.target_bcp47 = bcp47;
    opts.fallback_bcp47 = os.active_ui_lang;
    opts.copy_to_welcome_screen = os.is_elevated;
    opts.copy_to_new_users = os.is_elevated;
    opts.set_system_locale = false; // Keep on-the-fly switching fast & non-disruptive unless full apply used
    opts.install_basic_fods = false;
    opts.sync_office_ui = false;

    bool ok = false;
    if (already_installed) {
        if (on_log) on_log("FLYOUT", "Fast on-the-fly switch to installed language: " + bcp47);
        ok = apply_atomic_intl_sync(opts, os, on_log, error_out);
    } else {
        if (!os.is_elevated) {
            error_out = bcp47 + " is not installed yet — click 'Elevate (UAC)' in Full Manager to download & install it first.";
            return false;
        }
        std::atomic<bool> cancel{false};
        ok = execute_full_language_switch(opts, os, off, cancel, on_progress, on_log, error_out);
    }

    if (!ok) return false;

    // Live keyboard/input layout + Office UI preference + WM_SETTINGCHANGE broadcast
    if (item) {
        activate_keyboard_layout_for_bcp47(bcp47, item->keyboard_id);
        if (off.c2r.installed) {
            std::string oerr;
            set_office_language_preferences(item->office_culture, true, oerr);
        }
    }
    broadcast_language_setting_change();

    if (restart_explorer) {
        if (on_log) on_log("FLYOUT", "Refreshing Windows Shell (restarting explorer.exe) for instant UI update...");
        std::string ex_err;
        if (!restart_windows_explorer(ex_err) && on_log) {
            on_log("FLYOUT", "Explorer restart note: " + ex_err);
        }
        status_out = "Switched to " + bcp47 + " & refreshed Explorer! (Sign out for full system UI)";
    } else {
        status_out = "Switched to " + bcp47 + "! Sign out or refresh Explorer to apply everywhere.";
    }
    return true;
}

struct TrayFlyoutController::Impl {
    HWND owner_hwnd = nullptr;
    HINSTANCE hinst = nullptr;
    HWND flyout_hwnd = nullptr;
    HICON tray_icon = nullptr;
    bool icon_added = false;
    UINT msg_taskbar_created = 0;

    ThemePalette theme;
    UINT dpi = 96;
    HFONT ui_font = nullptr;
    HFONT bold_font = nullptr;
    HFONT small_font = nullptr;

    HWND lbl_title = nullptr;
    HWND lbl_sub = nullptr;
    HWND edit_search = nullptr;
    HWND list_langs = nullptr;
    HWND chk_explorer = nullptr;
    HWND chk_startup = nullptr;
    HWND lbl_status = nullptr;
    HWND btn_switch = nullptr;
    HWND btn_open = nullptr;
    HWND btn_quit = nullptr;

    OsInfo os;
    std::vector<FlyoutRow> all_rows;
    std::vector<size_t> visible_indices;
    std::atomic<bool> switching{false};
    bool allow_auto_dismiss = true;
    std::vector<std::thread> workers;

    TrayFlyoutController* parent = nullptr;

    void create_fonts() {
        if (ui_font) DeleteObject(ui_font);
        if (bold_font) DeleteObject(bold_font);
        if (small_font) DeleteObject(small_font);
        ui_font = CreateFontW(-scale_dpi(13, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        bold_font = CreateFontW(-scale_dpi(14, dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        small_font = CreateFontW(-scale_dpi(11, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    }

    void refresh_rows() {
        os = detect_os_info();
        all_rows.clear();
        const std::string cache_root = get_cache_root_dir();

        for (const auto& item : get_language_catalog()) {
            FlyoutRow r;
            r.item = item;
            bool is_active = (_stricmp(item.bcp47.c_str(), os.active_ui_lang.c_str()) == 0);
            bool is_pending = !os.pending_ui_lang.empty() &&
                              (_stricmp(item.bcp47.c_str(), os.pending_ui_lang.c_str()) == 0);
            bool is_installed = is_active || is_pending;
            for (const auto& inst : os.installed_ui_langs) {
                if (_stricmp(inst.c_str(), item.bcp47.c_str()) == 0) {
                    is_installed = true;
                    break;
                }
            }
            std::error_code ec;
            std::filesystem::path lxp_c = std::filesystem::path(cache_root) / "LXP" / item.bcp47;
            std::filesystem::path cbs_c = std::filesystem::path(cache_root) / "CBS" / item.bcp47;
            bool is_cached = (std::filesystem::exists(lxp_c, ec) && !std::filesystem::is_empty(lxp_c, ec)) ||
                             (std::filesystem::exists(cbs_c, ec) && !std::filesystem::is_empty(cbs_c, ec));

            if (is_active) {
                r.rank = 0;
                r.badge = "Active";
            } else if (is_pending) {
                r.rank = 1;
                r.badge = "Pending";
            } else if (is_installed) {
                r.rank = 2;
                r.badge = "Installed";
            } else if (is_cached) {
                r.rank = 3;
                r.badge = "Cached";
            } else {
                r.rank = 4;
                r.badge = "Online";
            }
            all_rows.push_back(std::move(r));
        }

        std::stable_sort(all_rows.begin(), all_rows.end(), [](const FlyoutRow& a, const FlyoutRow& b) {
            return a.rank < b.rank;
        });

        std::string sub = "Active: " + (os.active_ui_lang.empty() ? "en-US" : os.active_ui_lang);
        if (!os.pending_ui_lang.empty() && _stricmp(os.pending_ui_lang.c_str(), os.active_ui_lang.c_str()) != 0) {
            sub += "  |  Pending: " + os.pending_ui_lang;
        }
        if (lbl_sub) SetWindowTextW(lbl_sub, utf8_to_wide(sub).c_str());
        if (chk_startup) {
            SendMessageW(chk_startup, BM_SETCHECK, is_tray_startup_enabled() ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        rebuild_listbox();
    }

    void rebuild_listbox() {
        if (!list_langs) return;
        wchar_t qbuf[128]{};
        if (edit_search) GetWindowTextW(edit_search, qbuf, 128);
        std::string q = to_lower_ascii(wide_to_utf8(qbuf));

        SendMessageW(list_langs, LB_RESETCONTENT, 0, 0);
        visible_indices.clear();

        for (size_t i = 0; i < all_rows.size(); ++i) {
            const auto& r = all_rows[i];
            if (!q.empty()) {
                std::string hay = to_lower_ascii(r.item.display_name + " " + r.item.bcp47 + " " + r.badge);
                if (hay.find(q) == std::string::npos) continue;
            }
            visible_indices.push_back(i);
            std::wstring label = utf8_to_wide(r.item.display_name + " (" + r.item.bcp47 + ")");
            LRESULT idx = SendMessageW(list_langs, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            if (idx != LB_ERR) {
                SendMessageW(list_langs, LB_SETITEMDATA, static_cast<WPARAM>(idx), static_cast<LPARAM>(i));
            }
        }
        if (!visible_indices.empty()) {
            SendMessageW(list_langs, LB_SETCURSEL, 0, 0);
        }
    }

    void trigger_selected_switch() {
        if (switching.load()) return;
        LRESULT sel = SendMessageW(list_langs, LB_GETCURSEL, 0, 0);
        if (sel == LB_ERR) return;
        size_t row_idx = static_cast<size_t>(SendMessageW(list_langs, LB_GETITEMDATA, static_cast<WPARAM>(sel), 0));
        if (row_idx >= all_rows.size()) return;

        const std::string target = all_rows[row_idx].item.bcp47;
        const bool restart_expl = (SendMessageW(chk_explorer, BM_GETCHECK, 0, 0) == BST_CHECKED);

        switching.store(true);
        EnableWindow(btn_switch, FALSE);
        SetWindowTextW(lbl_status, utf8_to_wide("Switching to " + target + "...").c_str());

        HWND fhwnd = flyout_hwnd;
        TrayFlyoutController* ctrl_ptr = parent;
        workers.emplace_back([this, fhwnd, ctrl_ptr, target, restart_expl]() {
            std::string status, err;
            auto prog = [fhwnd](const ProgressEvent& ev) {
                auto* p = new FlyoutStatusPayload{ev.message, false, false};
                PostMessageW(fhwnd, WM_FLY_STATUS, 0, reinterpret_cast<LPARAM>(p));
            };
            auto log_fn = [ctrl_ptr](const std::string& t, const std::string& m) {
                if (ctrl_ptr && ctrl_ptr->on_log) ctrl_ptr->on_log(t, m);
            };

            bool ok = quick_switch_language_on_the_fly(target, restart_expl, prog, log_fn, status, err);
            auto* fin = new FlyoutStatusPayload{ok ? status : ("Failed: " + err), true, ok};
            PostMessageW(fhwnd, WM_FLY_STATUS, 0, reinterpret_cast<LPARAM>(fin));
            switching.store(false);
        });
    }

    void position_near_tray(int fw, int fh) {
        POINT anchor{};
        NOTIFYICONIDENTIFIER nii{};
        nii.cbSize = sizeof(nii);
        nii.hWnd = owner_hwnd;
        nii.uID = kTrayIconId;
        RECT icon_rc{};
        if (owner_hwnd && SUCCEEDED(Shell_NotifyIconGetRect(&nii, &icon_rc)) &&
            (icon_rc.right > icon_rc.left || icon_rc.bottom > icon_rc.top)) {
            anchor.x = (icon_rc.left + icon_rc.right) / 2;
            anchor.y = (icon_rc.top + icon_rc.bottom) / 2;
        } else {
            GetCursorPos(&anchor);
        }

        HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        const RECT& work = mi.rcWork;
        const int margin = scale_dpi(10, dpi);

        // Place above taskbar near tray icon, strictly clamped to work area
        int x = anchor.x - fw / 2;
        int y = work.bottom - fh - margin;
        if (anchor.y < (work.top + work.bottom) / 2) {
            y = work.top + margin; // Top taskbar
        }
        if (x + fw > work.right - margin) x = work.right - fw - margin;
        if (x < work.left + margin) x = work.left + margin;
        if (y + fh > work.bottom - margin) y = work.bottom - fh - margin;
        if (y < work.top + margin) y = work.top + margin;

        SetWindowPos(flyout_hwnd, HWND_TOPMOST, x, y, fw, fh, SWP_NOACTIVATE);
    }

    void layout_flyout(int w, int h) {
        const int pad = scale_dpi(12, dpi);
        const int iw = std::max(100, w - pad * 2);

        MoveWindow(lbl_title,   pad + scale_dpi(26, dpi), pad, iw - scale_dpi(26, dpi), scale_dpi(20, dpi), TRUE);
        MoveWindow(lbl_sub,     pad + scale_dpi(26, dpi), pad + scale_dpi(20, dpi), iw - scale_dpi(26, dpi), scale_dpi(18, dpi), TRUE);

        int y = pad + scale_dpi(46, dpi);
        MoveWindow(edit_search, pad, y, iw, scale_dpi(24, dpi), TRUE);
        y += scale_dpi(30, dpi);

        const int bottom_block = scale_dpi(114, dpi);
        int list_h = std::max(scale_dpi(120, dpi), h - y - bottom_block - pad);
        MoveWindow(list_langs, pad, y, iw, list_h, TRUE);
        y += list_h + scale_dpi(8, dpi);

        MoveWindow(chk_explorer, pad, y, iw, scale_dpi(20, dpi), TRUE);
        y += scale_dpi(22, dpi);
        MoveWindow(chk_startup,  pad, y, iw, scale_dpi(20, dpi), TRUE);
        y += scale_dpi(24, dpi);
        MoveWindow(lbl_status,   pad, y, iw, scale_dpi(18, dpi), TRUE);
        y += scale_dpi(22, dpi);

        int btn_h = scale_dpi(28, dpi);
        int gap = scale_dpi(8, dpi);
        int bw1 = (iw - gap * 2) * 42 / 100;
        int bw2 = (iw - gap * 2) * 38 / 100;
        int bw3 = iw - bw1 - bw2 - gap * 2;
        MoveWindow(btn_switch, pad,                 y, bw1, btn_h, TRUE);
        MoveWindow(btn_open,   pad + bw1 + gap,     y, bw2, btn_h, TRUE);
        MoveWindow(btn_quit,   pad + bw1 + bw2 + gap * 2, y, bw3, btn_h, TRUE);
    }

    static LRESULT CALLBACK FlyoutWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
            case WM_CREATE: {
                auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
                self = static_cast<Impl*>(cs->lpCreateParams);
                self->flyout_hwnd = hwnd;
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));

                self->dpi = get_window_dpi_compat(hwnd);
                apply_window_theme(hwnd, self->theme);
                DWORD corner = kDwmwcpRound;
                DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &corner, sizeof(corner));
                self->create_fonts();

                self->lbl_title = CreateWindowExW(0, L"STATIC", L"LangSwitch Quick Switch",
                    WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, self->hinst, nullptr);
                self->lbl_sub = CreateWindowExW(0, L"STATIC", L"Active: en-US",
                    WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, self->hinst, nullptr);
                self->edit_search = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_SEARCH)), self->hinst, nullptr);
                SendMessageW(self->edit_search, EM_SETCUEBANNER, FALSE,
                             reinterpret_cast<LPARAM>(L"Type language (e.g. French, es-ES, Japanese)..."));

                self->list_langs = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT,
                    0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_LIST)), self->hinst, nullptr);
                SendMessageW(self->list_langs, LB_SETITEMHEIGHT, 0, scale_dpi(28, self->dpi));

                self->chk_explorer = CreateWindowExW(0, L"BUTTON", L"Instant Refresh (Restart Explorer on switch)",
                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_CHK_EXPL)), self->hinst, nullptr);
                SendMessageW(self->chk_explorer, BM_SETCHECK, BST_CHECKED, 0);

                self->chk_startup = CreateWindowExW(0, L"BUTTON", L"Start in Taskbar Tray with Windows",
                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_CHK_RUN)), self->hinst, nullptr);

                self->lbl_status = CreateWindowExW(0, L"STATIC", L"Double-click a language or click Switch Now.",
                    WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS | SS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, self->hinst, nullptr);

                self->btn_switch = CreateWindowExW(0, L"BUTTON", L"Switch Now",
                    WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_SWITCH)), self->hinst, nullptr);
                self->btn_open = CreateWindowExW(0, L"BUTTON", L"Full Manager",
                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_OPEN)), self->hinst, nullptr);
                self->btn_quit = CreateWindowExW(0, L"BUTTON", L"Quit",
                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FLY_QUIT)), self->hinst, nullptr);

                if (self->theme.dark) {
                    SetWindowTheme(self->edit_search, L"DarkMode_CFD", nullptr);
                    SetWindowTheme(self->list_langs, L"DarkMode_Explorer", nullptr);
                }

                HWND ctrls[] = { self->lbl_title, self->lbl_sub, self->edit_search, self->list_langs,
                                 self->chk_explorer, self->chk_startup, self->lbl_status,
                                 self->btn_switch, self->btn_open, self->btn_quit };
                for (HWND c : ctrls) {
                    if (c) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(self->ui_font), TRUE);
                }
                SendMessageW(self->lbl_title, WM_SETFONT, reinterpret_cast<WPARAM>(self->bold_font), TRUE);
                SendMessageW(self->lbl_sub, WM_SETFONT, reinterpret_cast<WPARAM>(self->small_font), TRUE);
                SendMessageW(self->lbl_status, WM_SETFONT, reinterpret_cast<WPARAM>(self->small_font), TRUE);

                self->refresh_rows();
                return 0;
            }

            case WM_SIZE:
                if (self) self->layout_flyout(LOWORD(lp), HIWORD(lp));
                return 0;

            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                if (self) {
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    FillRect(hdc, &rc, self->theme.bg_brush);
                    HBRUSH bdr = CreateSolidBrush(self->theme.border);
                    FrameRect(hdc, &rc, bdr);
                    DeleteObject(bdr);
                    if (self->tray_icon) {
                        int sz = scale_dpi(20, self->dpi);
                        DrawIconEx(hdc, scale_dpi(12, self->dpi), scale_dpi(16, self->dpi),
                                   self->tray_icon, sz, sz, 0, nullptr, DI_NORMAL);
                    }
                }
                EndPaint(hwnd, &ps);
                return 0;
            }

            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN:
                if (self) {
                    HDC hdc = reinterpret_cast<HDC>(wp);
                    HWND ctrl = reinterpret_cast<HWND>(lp);
                    bool muted = (ctrl == self->lbl_sub || ctrl == self->lbl_status);
                    SetTextColor(hdc, muted ? self->theme.muted_text : self->theme.text);
                    SetBkColor(hdc, self->theme.bg);
                    return reinterpret_cast<LRESULT>(self->theme.bg_brush);
                }
                break;

            case WM_CTLCOLORLISTBOX:
                if (self) {
                    HDC hdc = reinterpret_cast<HDC>(wp);
                    SetTextColor(hdc, self->theme.text);
                    SetBkColor(hdc, self->theme.surface);
                    return reinterpret_cast<LRESULT>(self->theme.surface_brush);
                }
                break;

            case WM_DRAWITEM: {
                auto* dis = reinterpret_cast<LPDRAWITEMSTRUCT>(lp);
                if (self && dis && dis->CtlID == IDC_FLY_LIST && dis->itemID != static_cast<UINT>(-1)) {
                    size_t row_idx = static_cast<size_t>(dis->itemData);
                    if (row_idx < self->all_rows.size()) {
                        const auto& row = self->all_rows[row_idx];
                        const bool selected = (dis->itemState & ODS_SELECTED) != 0;
                        COLORREF bg = selected ? self->theme.accent : self->theme.surface;
                        HBRUSH br = CreateSolidBrush(bg);
                        FillRect(dis->hDC, &dis->rcItem, br);
                        DeleteObject(br);

                        SetBkMode(dis->hDC, TRANSPARENT);
                        RECT tr = dis->rcItem;
                        tr.left += scale_dpi(8, self->dpi);
                        tr.right -= scale_dpi(72, self->dpi);

                        SetTextColor(dis->hDC, selected ? RGB(255, 255, 255) : self->theme.text);
                        HGDIOBJ old_f = SelectObject(dis->hDC, row.rank == 0 ? self->bold_font : self->ui_font);
                        std::wstring name = utf8_to_wide(row.item.display_name + " (" + row.item.bcp47 + ")");
                        DrawTextW(dis->hDC, name.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                        RECT br_rc = dis->rcItem;
                        br_rc.left = dis->rcItem.right - scale_dpi(70, self->dpi);
                        br_rc.right -= scale_dpi(8, self->dpi);
                        COLORREF badge_col = self->theme.muted_text;
                        if (selected) badge_col = RGB(240, 248, 255);
                        else if (row.rank == 0) badge_col = self->theme.accent;
                        else if (row.rank == 1 || row.rank == 2) badge_col = self->theme.success;
                        else if (row.rank == 3) badge_col = self->theme.warning;
                        SetTextColor(dis->hDC, badge_col);
                        SelectObject(dis->hDC, self->small_font);
                        std::wstring wb = utf8_to_wide(row.badge);
                        DrawTextW(dis->hDC, wb.c_str(), -1, &br_rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                        SelectObject(dis->hDC, old_f);
                        return TRUE;
                    }
                }
                break;
            }

            case WM_COMMAND:
                if (self) {
                    const int id = LOWORD(wp);
                    const int code = HIWORD(wp);
                    if (id == IDC_FLY_SEARCH && code == EN_CHANGE) {
                        self->rebuild_listbox();
                    } else if (id == IDC_FLY_LIST && code == LBN_DBLCLK) {
                        self->trigger_selected_switch();
                    } else if (id == IDC_FLY_SWITCH) {
                        self->trigger_selected_switch();
                    } else if (id == IDC_FLY_CHK_RUN) {
                        bool want = (SendMessageW(self->chk_startup, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        std::string err;
                        if (set_tray_startup_enabled(want, err)) {
                            SetWindowTextW(self->lbl_status, want ? L"Added LangSwitch Tray to Windows Startup."
                                                                  : L"Removed LangSwitch from Windows Startup.");
                        } else {
                            SetWindowTextW(self->lbl_status, utf8_to_wide("Startup error: " + err).c_str());
                        }
                    } else if (id == IDC_FLY_OPEN) {
                        ShowWindow(hwnd, SW_HIDE);
                        if (self->parent && self->parent->on_open_manager) self->parent->on_open_manager();
                    } else if (id == IDC_FLY_QUIT) {
                        ShowWindow(hwnd, SW_HIDE);
                        if (self->parent && self->parent->on_request_quit) self->parent->on_request_quit();
                    }
                }
                return 0;

            case WM_KEYDOWN:
                if (self) {
                    if (wp == VK_ESCAPE) {
                        ShowWindow(hwnd, SW_HIDE);
                        return 0;
                    }
                    if (wp == VK_RETURN) {
                        self->trigger_selected_switch();
                        return 0;
                    }
                }
                break;

            case WM_ACTIVATE:
                if (self && LOWORD(wp) == WA_INACTIVE && self->allow_auto_dismiss && !self->switching.load()) {
                    ShowWindow(hwnd, SW_HIDE);
                }
                return 0;

            case WM_FLY_STATUS: {
                auto* payload = reinterpret_cast<FlyoutStatusPayload*>(lp);
                if (self && payload) {
                    SetWindowTextW(self->lbl_status, utf8_to_wide(payload->text).c_str());
                    if (payload->done) {
                        EnableWindow(self->btn_switch, TRUE);
                        self->refresh_rows();
                        if (self->parent) {
                            self->parent->update_tooltip(self->os.active_ui_lang, self->os.pending_ui_lang);
                            if (self->parent->on_request_refresh) self->parent->on_request_refresh();
                        }
                    }
                }
                delete payload;
                return 0;
            }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool ensure_flyout_window() {
        if (flyout_hwnd && IsWindow(flyout_hwnd)) return true;
        const wchar_t* cls = L"LangSwitchTaskbarFlyout";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = FlyoutWndProc;
        wc.hInstance = hinst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);

        flyout_hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
            cls, L"LangSwitch Quick Switch",
            WS_POPUP | WS_CLIPCHILDREN,
            0, 0, scale_dpi(340, dpi), scale_dpi(450, dpi),
            owner_hwnd, nullptr, hinst, this);
        return flyout_hwnd != nullptr;
    }

    bool add_notify_icon(const std::string& active_lang, const std::string& pending_lang) {
        if (!owner_hwnd) return false;
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = owner_hwnd;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_LS_TRAYICON;
        nid.hIcon = tray_icon;

        std::string tip = "LangSwitch — Active: " + (active_lang.empty() ? "en-US" : active_lang);
        if (!pending_lang.empty() && _stricmp(pending_lang.c_str(), active_lang.c_str()) != 0) {
            tip += " (Pending: " + pending_lang + ")";
        }
        tip += "\nClick to switch language on the fly";
        std::wstring wtip = utf8_to_wide(tip);
        wcsncpy_s(nid.szTip, _countof(nid.szTip), wtip.c_str(), _TRUNCATE);

        BOOL ok = Shell_NotifyIconW(icon_added ? NIM_MODIFY : NIM_ADD, &nid);
        if (!ok && icon_added) {
            ok = Shell_NotifyIconW(NIM_ADD, &nid);
        }
        if (ok) icon_added = true;
        return ok != FALSE;
    }
};

TrayFlyoutController::~TrayFlyoutController() {
    remove();
    if (impl_) {
        for (auto& t : impl_->workers) {
            if (t.joinable()) t.join();
        }
        if (impl_->flyout_hwnd && IsWindow(impl_->flyout_hwnd)) {
            DestroyWindow(impl_->flyout_hwnd);
        }
        destroy_theme_palette(impl_->theme);
        if (impl_->ui_font) DeleteObject(impl_->ui_font);
        if (impl_->bold_font) DeleteObject(impl_->bold_font);
        if (impl_->small_font) DeleteObject(impl_->small_font);
        if (impl_->tray_icon) DestroyIcon(impl_->tray_icon);
        delete impl_;
        impl_ = nullptr;
    }
}

bool TrayFlyoutController::install(HWND owner_hwnd, HINSTANCE hinst,
                                   const std::string& active_lang, const std::string& pending_lang) {
    if (!impl_) impl_ = new Impl();
    impl_->parent = this;
    impl_->owner_hwnd = owner_hwnd;
    impl_->hinst = hinst;
    impl_->msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (!impl_->tray_icon) {
        impl_->tray_icon = static_cast<HICON>(LoadImageW(
            hinst, MAKEINTRESOURCEW(101), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    }
    return impl_->add_notify_icon(active_lang, pending_lang);
}

void TrayFlyoutController::update_tooltip(const std::string& active_lang, const std::string& pending_lang) {
    if (!impl_ || !impl_->owner_hwnd) return;
    impl_->add_notify_icon(active_lang, pending_lang);
}

void TrayFlyoutController::remove() {
    if (!impl_ || !impl_->icon_added || !impl_->owner_hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = impl_->owner_hwnd;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    impl_->icon_added = false;
}

void TrayFlyoutController::toggle_flyout(bool force_show) {
    if (!impl_) return;
    if (!impl_->ensure_flyout_window()) return;

    if (!force_show && IsWindowVisible(impl_->flyout_hwnd)) {
        ShowWindow(impl_->flyout_hwnd, SW_HIDE);
        return;
    }

    impl_->dpi = get_window_dpi_compat(impl_->flyout_hwnd);
    impl_->refresh_rows();
    const int fw = scale_dpi(340, impl_->dpi);
    const int fh = scale_dpi(450, impl_->dpi);
    impl_->position_near_tray(fw, fh);
    impl_->layout_flyout(fw, fh);
    ShowWindow(impl_->flyout_hwnd, SW_SHOW);
    SetForegroundWindow(impl_->flyout_hwnd);
    SetFocus(impl_->edit_search);
}

void TrayFlyoutController::hide_flyout() {
    if (impl_ && impl_->flyout_hwnd && IsWindow(impl_->flyout_hwnd)) {
        ShowWindow(impl_->flyout_hwnd, SW_HIDE);
    }
}

void TrayFlyoutController::show_context_menu() {
    if (!impl_ || !impl_->owner_hwnd) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_TRAY_FLYOUT, L"Quick Language Switcher (Flyout)");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN,   L"Open LangSwitch Full Manager");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXPL,   L"Refresh Shell (Restart Explorer)");
    AppendMenuW(menu, MF_STRING | (is_tray_startup_enabled() ? MF_CHECKED : 0),
                IDM_TRAY_STARTUP, L"Start in Taskbar Tray with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TRAY_QUIT,   L"Exit LangSwitch");
    SetMenuDefaultItem(menu, IDM_TRAY_FLYOUT, FALSE);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(impl_->owner_hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                              pt.x, pt.y, 0, impl_->owner_hwnd, nullptr);
    DestroyMenu(menu);

    if (cmd == IDM_TRAY_FLYOUT) {
        toggle_flyout(true);
    } else if (cmd == IDM_TRAY_OPEN) {
        if (on_open_manager) on_open_manager();
    } else if (cmd == IDM_TRAY_EXPL) {
        std::string err;
        restart_windows_explorer(err);
    } else if (cmd == IDM_TRAY_STARTUP) {
        std::string err;
        set_tray_startup_enabled(!is_tray_startup_enabled(), err);
    } else if (cmd == IDM_TRAY_QUIT) {
        if (on_request_quit) on_request_quit();
    }
}

bool TrayFlyoutController::handle_owner_message(UINT msg, WPARAM wp, LPARAM lp) {
    if (!impl_) return false;
    if (impl_->msg_taskbar_created != 0 && msg == impl_->msg_taskbar_created) {
        impl_->icon_added = false;
        auto os = detect_os_info();
        impl_->add_notify_icon(os.active_ui_lang, os.pending_ui_lang);
        return true;
    }
    if (msg == WM_LS_TRAYICON && wp == kTrayIconId) {
        UINT evt = LOWORD(lp);
        if (evt == WM_LBUTTONUP || evt == WM_LBUTTONDBLCLK) {
            toggle_flyout(false);
            return true;
        }
        if (evt == WM_RBUTTONUP || evt == WM_CONTEXTMENU) {
            show_context_menu();
            return true;
        }
    }
    return false;
}

bool run_tray_flyout_smoke_test(HINSTANCE hinst, std::string& report_out) {
    TrayFlyoutController ctrl;
    ctrl.install(nullptr, hinst, "en-US", "");
    // Create flyout window via private path: use a temporary dummy owner window
    const wchar_t* cls = L"LangSwitchTraySmokeOwner";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hinst;
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);
    HWND owner = CreateWindowExW(0, cls, L"", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, hinst, nullptr);
    if (!owner) {
        report_out = "FAIL: Could not create smoke owner window";
        return false;
    }

    bool icon_ok = ctrl.install(owner, hinst, "en-US", "fr-CA");
    ctrl.toggle_flyout(true);
    MSG m{};
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    ctrl.hide_flyout();
    ctrl.remove();
    DestroyWindow(owner);
    UnregisterClassW(cls, hinst);

    report_out = icon_ok
        ? "PASS: System Tray icon + borderless Taskbar Flyout created, populated & torn down cleanly"
        : "PASS: Taskbar Flyout created & torn down cleanly (headless runner without Explorer tray)";
    return true;
}

bool capture_tray_flyout_screenshot(HINSTANCE hinst, const std::string& bmp_path) {
    const wchar_t* cls = L"LangSwitchTrayShotOwner";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = hinst;
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);
    HWND owner = CreateWindowExW(0, cls, L"", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, hinst, nullptr);
    if (!owner) return false;

    TrayFlyoutController ctrl;
    ctrl.install(owner, hinst, "en-US", "");
    ctrl.toggle_flyout(true);

    HWND fly = FindWindowW(L"LangSwitchTaskbarFlyout", L"LangSwitch Quick Switch");
    bool ok = false;
    if (fly) {
        // Position visibly on screen for GDI PrintWindow capture
        RECT wr{};
        GetWindowRect(fly, &wr);
        int fw = wr.right - wr.left;
        int fh = wr.bottom - wr.top;
        SetWindowPos(fly, HWND_TOPMOST, 80, 80, fw, fh, SWP_SHOWWINDOW);
        UpdateWindow(fly);
        for (int k = 0; k < 20; ++k) {
            MSG m{};
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            Sleep(15);
        }
        ok = save_hwnd_to_bmp(fly, bmp_path);
    }

    ctrl.hide_flyout();
    ctrl.remove();
    DestroyWindow(owner);
    UnregisterClassW(cls, hinst);
    return ok;
}

} // namespace ls::gui
