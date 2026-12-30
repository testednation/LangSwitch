#pragma once

#include <windows.h>

#include <string>

namespace ls::gui {

struct ThemePalette {
    bool dark = false;
    COLORREF bg = RGB(243, 243, 243);
    COLORREF surface = RGB(255, 255, 255);
    COLORREF tab_surface = RGB(249, 249, 249);
    COLORREF border = RGB(218, 218, 218);
    COLORREF text = RGB(24, 24, 24);
    COLORREF muted_text = RGB(96, 96, 96);
    COLORREF accent = RGB(0, 103, 192);
    COLORREF success = RGB(16, 124, 16);
    COLORREF warning = RGB(157, 93, 0);
    HBRUSH bg_brush = nullptr;
    HBRUSH surface_brush = nullptr;
    HBRUSH tab_surface_brush = nullptr;
};

bool is_system_dark_mode();
void init_app_dark_mode_support();
void apply_window_theme(HWND hwnd, ThemePalette& palette);
void destroy_theme_palette(ThemePalette& palette);
UINT get_window_dpi_compat(HWND hwnd);
int scale_dpi(int px, UINT dpi);

// Launches the LangSwitch native Win32 GUI message loop (optionally starting minimized in the taskbar tray).
int run_main_window(HINSTANCE hInstance, int nCmdShow, bool start_in_tray = false);

// Non-destructive GUI smoke test: creates hidden window, verifies icon, 44-lang list,
// search filter, all 5 tabs, live i18n switching, DPI layout, and clean teardown.
bool run_gui_smoke_test(HINSTANCE hInstance, std::string& report_out);

// Launches the real Win32 GUI window, cycles all 5 tabs, and captures pure-GDI BMP screenshots.
bool run_gui_screenshots(HINSTANCE hInstance, const std::string& out_dir, std::string& report_out);

} // namespace ls::gui
