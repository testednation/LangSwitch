#pragma once

#include <windows.h>

namespace ls::gui {

struct ThemePalette {
    bool dark = false;
    COLORREF bg = RGB(243, 243, 243);
    COLORREF surface = RGB(255, 255, 255);
    COLORREF border = RGB(218, 218, 218);
    COLORREF text = RGB(24, 24, 24);
    COLORREF muted_text = RGB(96, 96, 96);
    COLORREF accent = RGB(0, 103, 192);
    COLORREF success = RGB(16, 124, 16);
    COLORREF warning = RGB(157, 93, 0);
    HBRUSH bg_brush = nullptr;
    HBRUSH surface_brush = nullptr;
};

bool is_system_dark_mode();
void init_app_dark_mode_support();
void apply_window_theme(HWND hwnd, ThemePalette& palette);
void destroy_theme_palette(ThemePalette& palette);
UINT get_window_dpi_compat(HWND hwnd);
int scale_dpi(int px, UINT dpi);

// Launches the LangSwitch native Win32 GUI message loop.
int run_main_window(HINSTANCE hInstance, int nCmdShow);

} // namespace ls::gui
