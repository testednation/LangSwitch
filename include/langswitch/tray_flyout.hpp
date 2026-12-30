#pragma once

#include "langswitch/types.hpp"

#include <windows.h>

#include <functional>
#include <string>

namespace ls::gui {

// Custom window message sent by Shell_NotifyIconW to the main window
constexpr UINT WM_LS_TRAYICON = WM_APP + 20;

// Startup registry helpers (HKCU\Software\Microsoft\Windows\CurrentVersion\Run\LangSwitch)
bool is_tray_startup_enabled();
bool set_tray_startup_enabled(bool enabled, std::string& error_out);

// On-the-fly Windows language switch helpers
bool activate_keyboard_layout_for_bcp47(const std::string& bcp47, const std::string& keyboard_id);
void broadcast_language_setting_change();
bool restart_windows_explorer(std::string& error_out);

// Performs an on-the-fly language switch:
// - If already installed: applies intl.cpl + Win10/11 Set-WinUILanguageOverride + HKL + WM_SETTINGCHANGE + optional Explorer refresh.
// - If not installed yet: downloads single best build & installs first, then applies & refreshes.
bool quick_switch_language_on_the_fly(const std::string& bcp47,
                                      bool restart_explorer,
                                      const ProgressCallback& on_progress,
                                      const LogCallback& on_log,
                                      std::string& status_out,
                                      std::string& error_out);

// Native Win32 System Tray Icon + Borderless Taskbar Flyout controller
class TrayFlyoutController {
public:
    TrayFlyoutController() = default;
    ~TrayFlyoutController();

    TrayFlyoutController(const TrayFlyoutController&) = delete;
    TrayFlyoutController& operator=(const TrayFlyoutController&) = delete;

    // Callbacks back into the main window (show full manager, refresh audit, log, quit)
    std::function<void()> on_open_manager;
    std::function<void()> on_request_refresh;
    std::function<void()> on_request_quit;
    std::function<void(const std::string&, const std::string&)> on_log;

    bool install(HWND owner_hwnd, HINSTANCE hinst, const std::string& active_lang, const std::string& pending_lang);
    void update_tooltip(const std::string& active_lang, const std::string& pending_lang);
    void remove();

    void toggle_flyout(bool force_show = false);
    void hide_flyout();
    void show_context_menu();

    // Returns true if message was handled (WM_LS_TRAYICON or TaskbarCreated)
    bool handle_owner_message(UINT msg, WPARAM wp, LPARAM lp);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

// Smoke test & screenshot helpers for CI verification
bool run_tray_flyout_smoke_test(HINSTANCE hinst, std::string& report_out);
bool capture_tray_flyout_screenshot(HINSTANCE hinst, const std::string& bmp_path);

} // namespace ls::gui
