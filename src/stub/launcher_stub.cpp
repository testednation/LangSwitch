#include <windows.h>

namespace {

using FnIsWow64Process2 = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);

const wchar_t* detect_target_binary_name() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        auto fn = reinterpret_cast<FnIsWow64Process2>(GetProcAddress(k32, "IsWow64Process2"));
        if (fn) {
            USHORT proc_m = 0, native_m = 0;
            if (fn(GetCurrentProcess(), &proc_m, &native_m)) {
                if (native_m == 0xAA64) return L"LangSwitch-arm64.exe";
                if (native_m == 0x8664) return L"LangSwitch-x64.exe";
                if (native_m == 0x014C) return L"LangSwitch-x86.exe";
            }
        }
    }
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) return L"LangSwitch-x64.exe";
#ifdef PROCESSOR_ARCHITECTURE_ARM64
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) return L"LangSwitch-arm64.exe";
#endif
    return L"LangSwitch-x86.exe";
}

bool file_exists(const wchar_t* path) {
    DWORD attr = GetFileAttributesW(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

void build_sibling_path(const wchar_t* dir, const wchar_t* name, wchar_t* out, size_t cap) {
    size_t i = 0;
    while (dir[i] && i + 1 < cap) { out[i] = dir[i]; ++i; }
    size_t j = 0;
    while (name[j] && i + 1 < cap) { out[i++] = name[j++]; }
    out[i] = L'\0';
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    wchar_t self_path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, self_path, MAX_PATH) == 0) return 1;

    // Keep trailing backslash of parent directory
    wchar_t* last_slash = nullptr;
    for (wchar_t* p = self_path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') last_slash = p;
    }
    if (last_slash) *(last_slash + 1) = L'\0';
    else self_path[0] = L'\0';

    wchar_t target[MAX_PATH * 2]{};
    build_sibling_path(self_path, detect_target_binary_name(), target, MAX_PATH * 2);

    if (!file_exists(target)) {
        build_sibling_path(self_path, L"LangSwitch-x64.exe", target, MAX_PATH * 2);
    }
    if (!file_exists(target)) {
        build_sibling_path(self_path, L"LangSwitch-x86.exe", target, MAX_PATH * 2);
    }
    if (!file_exists(target)) {
        MessageBoxW(nullptr, L"Could not locate matching LangSwitch architecture binary (LangSwitch-x64.exe / -x86.exe / -arm64.exe).",
                    L"LangSwitch Launcher", MB_ICONERROR);
        return 2;
    }

    wchar_t cmd[4096]{};
    size_t k = 0;
    cmd[k++] = L'"';
    for (size_t i = 0; target[i] && k + 4 < 4096; ++i) cmd[k++] = target[i];
    cmd[k++] = L'"';
    if (lpCmdLine && lpCmdLine[0] != L'\0') {
        cmd[k++] = L' ';
        for (size_t i = 0; lpCmdLine[i] && k + 1 < 4096; ++i) cmd[k++] = lpCmdLine[i];
    }
    cmd[k] = L'\0';

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    HANDLE h_in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE h_out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE h_err = GetStdHandle(STD_ERROR_HANDLE);
    BOOL inherit = FALSE;
    if ((h_out && h_out != INVALID_HANDLE_VALUE) || (h_err && h_err != INVALID_HANDLE_VALUE)) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = h_in;
        si.hStdOutput = h_out;
        si.hStdError = h_err;
        inherit = TRUE;
    }

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, inherit, 0, nullptr, nullptr, &si, &pi)) {
        MessageBoxW(nullptr, L"Failed to launch LangSwitch architecture binary.", L"LangSwitch Launcher", MB_ICONERROR);
        return 3;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exit_code);
}
