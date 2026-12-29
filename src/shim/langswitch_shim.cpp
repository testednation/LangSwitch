#include "langswitch/string_overlay.hpp"

#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

using FnLoadStringW          = int(WINAPI*)(HINSTANCE, UINT, LPWSTR, int);
using FnSetWindowTextW       = BOOL(WINAPI*)(HWND, LPCWSTR);
using FnCreateWindowExW      = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using FnMessageBoxW          = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);
using FnAppendMenuW          = BOOL(WINAPI*)(HMENU, UINT, UINT_PTR, LPCWSTR);
using FnSHLoadIndirectString = HRESULT(WINAPI*)(PCWSTR, PWSTR, UINT, void**);

struct ShimState {
    std::mutex mu;
    ls::StringOverlayTable overlay;
    ls::StringOverlayTable captured;
    std::string main_mod;
    std::wstring capture_out_path;
    bool overlay_active = false;
    bool capture_active = false;
    // Pinned buffers for LoadStringW(..., cchBufferMax == 0) callers:
    // Each vector holds [length_word, chars..., L'\0'], pointer returned is &vec[1].
    std::map<std::pair<std::string, uint32_t>, std::vector<wchar_t>> pinned_res;

    FnLoadStringW          orig_LoadStringW          = nullptr;
    FnSetWindowTextW       orig_SetWindowTextW       = nullptr;
    FnCreateWindowExW      orig_CreateWindowExW      = nullptr;
    FnMessageBoxW          orig_MessageBoxW          = nullptr;
    FnAppendMenuW          orig_AppendMenuW          = nullptr;
    FnSHLoadIndirectString orig_SHLoadIndirectString = nullptr;
};

ShimState* g_shim = nullptr;

std::string wide_to_utf8_local(const wchar_t* ws, int len = -1) {
    if (!ws) return {};
    if (len == 0) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws, len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, len, out.data(), needed, nullptr, nullptr);
    if (len == -1 && !out.empty() && out.back() == '\0') out.pop_back();
    return out;
}

std::wstring utf8_to_wide_local(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string module_basename_from_hinst(HINSTANCE hinst) {
    wchar_t path[MAX_PATH]{};
    if (GetModuleFileNameW(hinst, path, MAX_PATH) == 0) {
        return g_shim ? g_shim->main_mod : std::string();
    }
    return ls::normalize_overlay_module_name(wide_to_utf8_local(path));
}

std::optional<std::wstring> translate_literal_w(LPCWSTR text) {
    if (!g_shim || !text || text[0] == L'\0') return std::nullopt;
    std::string utf8 = wide_to_utf8_local(text);
    if (g_shim->capture_active) {
        std::lock_guard<std::mutex> lk(g_shim->mu);
        if (g_shim->captured.module_text[g_shim->main_mod].find(utf8) == g_shim->captured.module_text[g_shim->main_mod].end()) {
            g_shim->captured.module_text[g_shim->main_mod][utf8] = utf8;
        }
    }
    if (!g_shim->overlay_active) return std::nullopt;
    auto hit = ls::lookup_overlay_text(g_shim->overlay, g_shim->main_mod, utf8);
    if (!hit) return std::nullopt;
    return utf8_to_wide_local(*hit);
}

int WINAPI hooked_LoadStringW(HINSTANCE hInstance, UINT uID, LPWSTR lpBuffer, int cchBufferMax) {
    FnLoadStringW orig = (g_shim && g_shim->orig_LoadStringW) ? g_shim->orig_LoadStringW : &LoadStringW;
    if (!g_shim) return orig(hInstance, uID, lpBuffer, cchBufferMax);

    const std::string mod = module_basename_from_hinst(hInstance);

    if (g_shim->overlay_active) {
        if (auto hit = ls::lookup_overlay_string_by_id(g_shim->overlay, mod, uID)) {
            std::wstring w = utf8_to_wide_local(*hit);
            if (cchBufferMax == 0) {
                if (!lpBuffer) return 0;
                std::lock_guard<std::mutex> lk(g_shim->mu);
                auto& pinned = g_shim->pinned_res[{mod, uID}];
                pinned.clear();
                pinned.reserve(w.size() + 2);
                pinned.push_back(static_cast<wchar_t>(w.size()));
                pinned.insert(pinned.end(), w.begin(), w.end());
                pinned.push_back(L'\0');
                *reinterpret_cast<LPCWSTR*>(lpBuffer) = &pinned[1];
                return static_cast<int>(w.size());
            }
            if (!lpBuffer || cchBufferMax < 0) return 0;
            int copy_n = static_cast<int>(std::min<size_t>(w.size(), static_cast<size_t>(cchBufferMax - 1)));
            if (copy_n > 0) std::wmemcpy(lpBuffer, w.c_str(), static_cast<size_t>(copy_n));
            lpBuffer[copy_n] = L'\0';
            return copy_n;
        }
    }

    int ret = orig(hInstance, uID, lpBuffer, cchBufferMax);
    if (ret > 0 && lpBuffer) {
        std::string orig_utf8;
        if (cchBufferMax == 0) {
            LPCWSTR ptr = *reinterpret_cast<LPCWSTR*>(lpBuffer);
            if (ptr) orig_utf8 = wide_to_utf8_local(ptr, ret);
        } else {
            orig_utf8 = wide_to_utf8_local(lpBuffer, ret);
        }

        if (g_shim->capture_active && !orig_utf8.empty()) {
            std::lock_guard<std::mutex> lk(g_shim->mu);
            g_shim->captured.module_strings[mod][uID] = orig_utf8;
        }

        // Also allow [global.text] / [<mod>.text] fallback when no exact ID matched
        if (g_shim->overlay_active && cchBufferMax > 0 && !orig_utf8.empty()) {
            if (auto txt = ls::lookup_overlay_text(g_shim->overlay, mod, orig_utf8)) {
                std::wstring w = utf8_to_wide_local(*txt);
                int copy_n = static_cast<int>(std::min<size_t>(w.size(), static_cast<size_t>(cchBufferMax - 1)));
                if (copy_n > 0) std::wmemcpy(lpBuffer, w.c_str(), static_cast<size_t>(copy_n));
                lpBuffer[copy_n] = L'\0';
                return copy_n;
            }
        }
    }
    return ret;
}

BOOL WINAPI hooked_SetWindowTextW(HWND hwnd, LPCWSTR lpString) {
    FnSetWindowTextW orig = (g_shim && g_shim->orig_SetWindowTextW) ? g_shim->orig_SetWindowTextW : &SetWindowTextW;
    if (auto rep = translate_literal_w(lpString)) {
        return orig(hwnd, rep->c_str());
    }
    return orig(hwnd, lpString);
}

HWND WINAPI hooked_CreateWindowExW(DWORD exStyle, LPCWSTR cls, LPCWSTR title, DWORD style,
                                   int x, int y, int w, int h, HWND parent, HMENU menu,
                                   HINSTANCE hinst, LPVOID param) {
    FnCreateWindowExW orig = (g_shim && g_shim->orig_CreateWindowExW) ? g_shim->orig_CreateWindowExW : &CreateWindowExW;
    if (auto rep = translate_literal_w(title)) {
        return orig(exStyle, cls, rep->c_str(), style, x, y, w, h, parent, menu, hinst, param);
    }
    return orig(exStyle, cls, title, style, x, y, w, h, parent, menu, hinst, param);
}

int WINAPI hooked_MessageBoxW(HWND hwnd, LPCWSTR text, LPCWSTR caption, UINT type) {
    FnMessageBoxW orig = (g_shim && g_shim->orig_MessageBoxW) ? g_shim->orig_MessageBoxW : &MessageBoxW;
    auto r_text = translate_literal_w(text);
    auto r_cap  = translate_literal_w(caption);
    return orig(hwnd, r_text ? r_text->c_str() : text, r_cap ? r_cap->c_str() : caption, type);
}

BOOL WINAPI hooked_AppendMenuW(HMENU hMenu, UINT uFlags, UINT_PTR uIDNewItem, LPCWSTR lpNewItem) {
    FnAppendMenuW orig = (g_shim && g_shim->orig_AppendMenuW) ? g_shim->orig_AppendMenuW : &AppendMenuW;
    if ((uFlags & (MF_BITMAP | MF_OWNERDRAW | MF_SEPARATOR)) == 0 && lpNewItem) {
        if (auto rep = translate_literal_w(lpNewItem)) {
            return orig(hMenu, uFlags, uIDNewItem, rep->c_str());
        }
    }
    return orig(hMenu, uFlags, uIDNewItem, lpNewItem);
}

HRESULT WINAPI hooked_SHLoadIndirectString(PCWSTR pszSource, PWSTR pszOutBuf, UINT cchOutBuf, void** ppvReserved) {
    FnSHLoadIndirectString orig = (g_shim && g_shim->orig_SHLoadIndirectString)
                                      ? g_shim->orig_SHLoadIndirectString : &SHLoadIndirectString;
    if (g_shim && pszSource && pszSource[0] == L'@') {
        std::string src = wide_to_utf8_local(pszSource);
        size_t comma = src.rfind(",-");
        if (comma != std::string::npos) {
            std::string mod = ls::normalize_overlay_module_name(src.substr(1, comma - 1));
            try {
                uint32_t id = static_cast<uint32_t>(std::stoul(src.substr(comma + 2)));
                if (g_shim->overlay_active) {
                    if (auto hit = ls::lookup_overlay_string_by_id(g_shim->overlay, mod, id)) {
                        std::wstring w = utf8_to_wide_local(*hit);
                        if (pszOutBuf && cchOutBuf > 0) {
                            size_t n = std::min<size_t>(w.size(), cchOutBuf - 1);
                            if (n > 0) std::wmemcpy(pszOutBuf, w.c_str(), n);
                            pszOutBuf[n] = L'\0';
                            return S_OK;
                        }
                    }
                }
            } catch (...) {}
        }
    }
    HRESULT hr = orig(pszSource, pszOutBuf, cchOutBuf, ppvReserved);
    if (SUCCEEDED(hr) && g_shim && pszOutBuf && cchOutBuf > 0) {
        if (auto rep = translate_literal_w(pszOutBuf)) {
            size_t n = std::min<size_t>(rep->size(), cchOutBuf - 1);
            if (n > 0) std::wmemcpy(pszOutBuf, rep->c_str(), n);
            pszOutBuf[n] = L'\0';
        }
    }
    return hr;
}

// Portable PE IAT patcher (architecture-neutral across x64, x86, ARM64).
// Matches either the classic Win32 DLL name or modern Win10/11 API-set / KERNELBASE forwarder DLLs.
void* patch_module_iat(HMODULE target_mod, const char* import_dll, const char* func_name, void* replacement) {
    if (!target_mod) return nullptr;
    auto* base = reinterpret_cast<uint8_t*>(target_mod);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0) return nullptr;

    void* first_prev = nullptr;
    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name != 0; ++desc) {
        const char* dll_name = reinterpret_cast<const char*>(base + desc->Name);
        bool dll_match = (_stricmp(dll_name, import_dll) == 0) ||
                         (_strnicmp(dll_name, "api-ms-win-", 11) == 0) ||
                         (_strnicmp(dll_name, "ext-ms-win-", 11) == 0) ||
                         (_stricmp(dll_name, "KERNELBASE.dll") == 0);
        if (!dll_match) continue;

        auto* orig_thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* iat_thunk = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);

        for (; orig_thunk->u1.AddressOfData != 0; ++orig_thunk, ++iat_thunk) {
            if (IMAGE_SNAP_BY_ORDINAL(orig_thunk->u1.Ordinal)) continue;
            auto* imp = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + orig_thunk->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(imp->Name), func_name) != 0) continue;

            DWORD old_prot = 0;
            if (VirtualProtect(&iat_thunk->u1.Function, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                void* prev = reinterpret_cast<void*>(iat_thunk->u1.Function);
                iat_thunk->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
                VirtualProtect(&iat_thunk->u1.Function, sizeof(void*), old_prot, &old_prot);
                if (!first_prev) first_prev = prev;
            }
        }
    }
    return first_prev;
}

void install_iat_hooks(ShimState& st) {
    HMODULE exe = GetModuleHandleW(nullptr);
    if (!exe) return;
    if (void* p = patch_module_iat(exe, "USER32.dll", "LoadStringW", reinterpret_cast<void*>(&hooked_LoadStringW))) {
        st.orig_LoadStringW = reinterpret_cast<FnLoadStringW>(p);
    }
    if (void* p = patch_module_iat(exe, "USER32.dll", "SetWindowTextW", reinterpret_cast<void*>(&hooked_SetWindowTextW))) {
        st.orig_SetWindowTextW = reinterpret_cast<FnSetWindowTextW>(p);
    }
    if (void* p = patch_module_iat(exe, "USER32.dll", "CreateWindowExW", reinterpret_cast<void*>(&hooked_CreateWindowExW))) {
        st.orig_CreateWindowExW = reinterpret_cast<FnCreateWindowExW>(p);
    }
    if (void* p = patch_module_iat(exe, "USER32.dll", "MessageBoxW", reinterpret_cast<void*>(&hooked_MessageBoxW))) {
        st.orig_MessageBoxW = reinterpret_cast<FnMessageBoxW>(p);
    }
    if (void* p = patch_module_iat(exe, "USER32.dll", "AppendMenuW", reinterpret_cast<void*>(&hooked_AppendMenuW))) {
        st.orig_AppendMenuW = reinterpret_cast<FnAppendMenuW>(p);
    }
    if (void* p = patch_module_iat(exe, "SHLWAPI.dll", "SHLoadIndirectString", reinterpret_cast<void*>(&hooked_SHLoadIndirectString))) {
        st.orig_SHLoadIndirectString = reinterpret_cast<FnSHLoadIndirectString>(p);
    }
}

bool read_file_win32(const wchar_t* path, std::string& out) {
    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(hf, &li) || li.QuadPart < 0 || li.QuadPart > (16LL << 20)) {
        CloseHandle(hf);
        return false;
    }
    out.resize(static_cast<size_t>(li.QuadPart));
    DWORD got = 0;
    BOOL ok = (li.QuadPart == 0) || ReadFile(hf, out.data(), static_cast<DWORD>(li.QuadPart), &got, nullptr);
    CloseHandle(hf);
    if (!ok) {
        out.clear();
        return false;
    }
    out.resize(got);
    return true;
}

void flush_captured_ini() {
    if (!g_shim || !g_shim->capture_active || g_shim->capture_out_path.empty()) return;
    std::string data = ls::serialize_string_overlay_ini(g_shim->captured);
    HANDLE hf = CreateFileW(g_shim->capture_out_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hf, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
        CloseHandle(hf);
    }
}

void init_shim() {
    auto* st = new ShimState();
    wchar_t exe_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    st->main_mod = ls::normalize_overlay_module_name(wide_to_utf8_local(exe_buf));

    wchar_t ini_env[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"LANGSWITCH_SHIM_INI", ini_env, MAX_PATH * 2) > 0) {
        std::string text;
        if (read_file_win32(ini_env, text)) {
            st->overlay = ls::parse_string_overlay_ini(text);
            st->overlay_active = true;
        }
    }

    wchar_t cap_env[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"LANGSWITCH_SHIM_CAPTURE", cap_env, MAX_PATH * 2) > 0) {
        st->capture_out_path = cap_env;
        st->captured.lang = "captured";
        st->captured.fallback = "en-US";
        st->capture_active = true;
    }

    g_shim = st;
    if (st->overlay_active || st->capture_active) {
        install_iat_hooks(*st);
    }
    if (st->capture_active) {
        flush_captured_ini();
    }
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        init_shim();
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        flush_captured_ini();
    }
    return TRUE;
}
