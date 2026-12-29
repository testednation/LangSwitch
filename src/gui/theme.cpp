#include "langswitch/gui.hpp"

#include <dwmapi.h>
#include <uxtheme.h>

namespace ls::gui {

namespace {

constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaUseImmersiveDarkModePre20H1 = 19;
constexpr DWORD kDwmwaSystemBackdropType = 38;
constexpr DWORD kDwmSbtMainWindow = 2; // Mica on Win11 22H2+

using FnSetPreferredAppMode = int(WINAPI*)(int);
using FnFlushMenuThemes = void(WINAPI*)();
using FnGetDpiForWindow = UINT(WINAPI*)(HWND);

} // namespace

bool is_system_dark_mode() {
    DWORD value = 1; // Default light if key missing (e.g. Win 8 / 8.1)
    DWORD size = sizeof(value);
    if (RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme",
            RRF_RT_REG_DWORD,
            nullptr,
            &value,
            &size) == ERROR_SUCCESS) {
        return value == 0;
    }
    return false;
}

void init_app_dark_mode_support() {
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    // Ordinal 135: SetPreferredAppMode(AllowDark = 1) on Windows 10 1903+ / Windows 11
    auto set_mode = reinterpret_cast<FnSetPreferredAppMode>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
    auto flush_menus = reinterpret_cast<FnFlushMenuThemes>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
    if (set_mode) set_mode(1); // AllowDark
    if (flush_menus) flush_menus();
    FreeLibrary(ux);
}

void destroy_theme_palette(ThemePalette& palette) {
    if (palette.bg_brush) { DeleteObject(palette.bg_brush); palette.bg_brush = nullptr; }
    if (palette.surface_brush) { DeleteObject(palette.surface_brush); palette.surface_brush = nullptr; }
    if (palette.tab_surface_brush) { DeleteObject(palette.tab_surface_brush); palette.tab_surface_brush = nullptr; }
}

void apply_window_theme(HWND hwnd, ThemePalette& palette) {
    destroy_theme_palette(palette);
    palette.dark = is_system_dark_mode();

    if (palette.dark) {
        palette.bg = RGB(32, 32, 32);
        palette.surface = RGB(43, 43, 43);
        palette.tab_surface = RGB(40, 40, 40);
        palette.border = RGB(66, 66, 66);
        palette.text = RGB(242, 242, 242);
        palette.muted_text = RGB(175, 175, 175);
        palette.accent = RGB(96, 205, 255);
        palette.success = RGB(108, 203, 95);
        palette.warning = RGB(252, 225, 0);
    } else {
        palette.bg = RGB(243, 243, 243);
        palette.surface = RGB(255, 255, 255);
        palette.tab_surface = RGB(249, 249, 249);
        palette.border = RGB(214, 214, 214);
        palette.text = RGB(24, 24, 24);
        palette.muted_text = RGB(96, 96, 96);
        palette.accent = RGB(0, 103, 192);
        palette.success = RGB(16, 124, 16);
        palette.warning = RGB(157, 93, 0);
    }

    palette.bg_brush = CreateSolidBrush(palette.bg);
    palette.surface_brush = CreateSolidBrush(palette.surface);
    palette.tab_surface_brush = CreateSolidBrush(palette.tab_surface);

    // Apply dark titlebar on Win10 1903+ / Win11 (silently ignored on Win8/8.1)
    BOOL dark_val = palette.dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &dark_val, sizeof(dark_val)))) {
        DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkModePre20H1, &dark_val, sizeof(dark_val));
    }

    // Best-effort Mica backdrop on Win11 22H2+ (ignored on Win8/8.1/10)
    DWORD backdrop = kDwmSbtMainWindow;
    DwmSetWindowAttribute(hwnd, kDwmwaSystemBackdropType, &backdrop, sizeof(backdrop));
}

UINT get_window_dpi_compat(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<FnGetDpiForWindow>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn && hwnd) {
            UINT dpi = fn(hwnd);
            if (dpi > 0) return dpi;
        }
    }
    HDC hdc = GetDC(hwnd);
    UINT dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

int scale_dpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

} // namespace ls::gui
