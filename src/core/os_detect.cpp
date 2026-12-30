#include "langswitch/os_detect.hpp"

#include <windows.h>
#include <shellapi.h>

#include <cstring>
#include <vector>

namespace ls {

namespace {

using FnRtlGetVersion = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
using FnSLGetWindowsInformationDWORD = HRESULT(WINAPI*)(PCWSTR, DWORD*);
using FnIsWow64Process2 = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);

std::string read_reg_string(HKEY root, const wchar_t* subkey, const wchar_t* value) {
    DWORD size = 0;
    if (RegGetValueW(root, subkey, value, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size == 0) {
        return {};
    }
    std::wstring buf(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, subkey, value, RRF_RT_REG_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS) {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return wide_to_utf8(buf);
}

DWORD read_reg_dword(HKEY root, const wchar_t* subkey, const wchar_t* value, DWORD fallback = 0) {
    DWORD out = fallback;
    DWORD size = sizeof(out);
    RegGetValueW(root, subkey, value, RRF_RT_REG_DWORD, nullptr, &out, &size);
    return out;
}

bool check_is_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elev{};
    DWORD len = sizeof(elev);
    bool result = false;
    if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &len)) {
        result = (elev.TokenIsElevated != 0);
    }
    CloseHandle(token);
    return result;
}

Arch detect_host_arch() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        auto fn = reinterpret_cast<FnIsWow64Process2>(GetProcAddress(k32, "IsWow64Process2"));
        if (fn) {
            USHORT proc_machine = 0, native_machine = 0;
            if (fn(GetCurrentProcess(), &proc_machine, &native_machine)) {
                if (native_machine == 0xAA64) return Arch::Arm64; // IMAGE_FILE_MACHINE_ARM64
                if (native_machine == 0x8664) return Arch::X64;   // IMAGE_FILE_MACHINE_AMD64
                if (native_machine == 0x014C) return Arch::X86;   // IMAGE_FILE_MACHINE_I386
            }
        }
    }
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    switch (si.wProcessorArchitecture) {
        case PROCESSOR_ARCHITECTURE_AMD64: return Arch::X64;
        case PROCESSOR_ARCHITECTURE_INTEL: return Arch::X86;
#ifdef PROCESSOR_ARCHITECTURE_ARM64
        case PROCESSOR_ARCHITECTURE_ARM64: return Arch::Arm64;
#endif
        default: return Arch::Unknown;
    }
}

} // namespace

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

OsInfo detect_os_info() {
    OsInfo info;
    info.arch = detect_host_arch();
    info.is_elevated = check_is_elevated();

    // True OS version via RtlGetVersion (never spoofed by manifest/compat shims)
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto rtl_ver = reinterpret_cast<FnRtlGetVersion>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (rtl_ver) {
            RTL_OSVERSIONINFOW vi{};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (rtl_ver(&vi) == 0) {
                info.major = vi.dwMajorVersion;
                info.minor = vi.dwMinorVersion;
                info.build = vi.dwBuildNumber;
            }
        }
    }

    const wchar_t* kCv = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    info.ubr = read_reg_dword(HKEY_LOCAL_MACHINE, kCv, L"UBR", 0);
    info.product_name = read_reg_string(HKEY_LOCAL_MACHINE, kCv, L"ProductName");
    info.edition_id = read_reg_string(HKEY_LOCAL_MACHINE, kCv, L"EditionID");

    // Windows 11 keeps "Windows 10" in ProductName for legacy compat; fix label for build >= 22000
    if (info.major == 10 && info.build >= 22000) {
        info.family = OsFamily::Win11;
        size_t pos = info.product_name.find("Windows 10");
        if (pos != std::string::npos) {
            info.product_name.replace(pos, 10, "Windows 11");
        }
    } else if (info.major == 10) {
        info.family = (info.build >= 17134) ? OsFamily::Win10Modern : OsFamily::Win10Pre1803;
    } else if (info.major == 6 && info.minor == 3) {
        info.family = OsFamily::Win81;
    } else if (info.major == 6 && info.minor == 2) {
        info.family = OsFamily::Win8;
    }

    // Authoritative Single Language / CountrySpecific check via Software Licensing API
    HMODULE slc = LoadLibraryExW(L"slc.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (slc) {
        auto fn = reinterpret_cast<FnSLGetWindowsInformationDWORD>(
            GetProcAddress(slc, "SLGetWindowsInformationDWORD"));
        if (fn) {
            DWORD allowed = 0;
            if (SUCCEEDED(fn(L"Kernel-MUI-Number-Allowed", &allowed))) {
                info.mui_number_allowed = allowed;
                info.single_language_lock = (allowed == 1);
            }
        }
        FreeLibrary(slc);
    }
    if (!info.single_language_lock) {
        if (info.edition_id == "CoreSingleLanguage" || info.edition_id == "CoreCountrySpecific") {
            info.single_language_lock = true;
            info.mui_number_allowed = 1;
        }
    }

    // Active User Preferred UI Languages
    ULONG num_langs = 0;
    ULONG buf_chars = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &num_langs, nullptr, &buf_chars) && buf_chars > 0) {
        std::wstring buf(buf_chars, L'\0');
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &num_langs, buf.data(), &buf_chars)) {
            const wchar_t* p = buf.c_str();
            while (*p) {
                std::string tag = wide_to_utf8(p);
                if (info.active_ui_lang.empty()) info.active_ui_lang = tag;
                info.installed_ui_langs.push_back(tag);
                p += wcslen(p) + 1;
            }
        }
    }

    // Also enumerate installed MUI language packs under HKLM\SYSTEM\CurrentControlSet\Control\MUI\UILanguages
    HKEY hmui = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\MUI\\UILanguages", 0, KEY_READ, &hmui) == ERROR_SUCCESS) {
        wchar_t name[64];
        DWORD idx = 0;
        while (true) {
            DWORD nlen = 64;
            if (RegEnumKeyExW(hmui, idx++, name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::string tag = wide_to_utf8(name);
            bool dup = false;
            for (const auto& existing : info.installed_ui_langs) {
                if (_stricmp(existing.c_str(), tag.c_str()) == 0) { dup = true; break; }
            }
            if (!dup) info.installed_ui_langs.push_back(tag);
        }
        RegCloseKey(hmui);
    }

    // Check HKCU\Control Panel\Desktop\PreferredUILanguagesPending (set when a new display language awaits sign-out/reboot)
    HKEY hdesk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", 0, KEY_READ, &hdesk) == ERROR_SUCCESS) {
        wchar_t pbuf[256]{};
        DWORD pcb = sizeof(pbuf);
        DWORD ptype = 0;
        if (RegQueryValueExW(hdesk, L"PreferredUILanguagesPending", nullptr, &ptype,
                             reinterpret_cast<LPBYTE>(pbuf), &pcb) == ERROR_SUCCESS &&
            (ptype == REG_MULTI_SZ || ptype == REG_SZ) && pbuf[0] != L'\0') {
            info.pending_ui_lang = wide_to_utf8(pbuf);
        }
        RegCloseKey(hdesk);
    }

    wchar_t sys_loc[LOCALE_NAME_MAX_LENGTH]{};
    if (GetSystemDefaultLocaleName(sys_loc, LOCALE_NAME_MAX_LENGTH) > 0) {
        info.system_locale = wide_to_utf8(sys_loc);
    }

    // Store presence check + enumerate provisioned Microsoft.LanguageExperiencePack<bcp47>_* packages
    HKEY hstore = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Appx\\AppxAllUserStore\\Applications",
                      0, KEY_READ, &hstore) == ERROR_SUCCESS) {
        info.store_installed = true;
        wchar_t app_name[256];
        DWORD idx = 0;
        constexpr const wchar_t* kLxpPrefix = L"Microsoft.LanguageExperiencePack";
        const size_t kPrefixLen = wcslen(kLxpPrefix);
        while (true) {
            DWORD nlen = 256;
            if (RegEnumKeyExW(hstore, idx++, app_name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            if (_wcsnicmp(app_name, kLxpPrefix, kPrefixLen) == 0) {
                const wchar_t* rest = app_name + kPrefixLen;
                const wchar_t* us = wcschr(rest, L'_');
                if (us && us > rest) {
                    std::string tag = wide_to_utf8(std::wstring(rest, static_cast<size_t>(us - rest)));
                    bool dup = false;
                    for (const auto& existing : info.installed_ui_langs) {
                        if (_stricmp(existing.c_str(), tag.c_str()) == 0) { dup = true; break; }
                    }
                    if (!dup) info.installed_ui_langs.push_back(tag);
                }
            }
        }
        RegCloseKey(hstore);
    }

    return info;
}

bool relaunch_elevated(const std::wstring& extra_args) {
    wchar_t exe_path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) == 0) return false;
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exe_path;
    sei.lpParameters = extra_args.empty() ? nullptr : extra_args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

} // namespace ls
