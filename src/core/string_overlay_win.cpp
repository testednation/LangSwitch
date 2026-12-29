#include "langswitch/string_overlay.hpp"
#include "langswitch/os_detect.hpp"

#include <windows.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

namespace ls {

namespace {

struct ResourceId {
    bool is_int = false;
    WORD int_id = 0;
    std::wstring str_id;

    LPCWSTR as_ptr() const {
        return is_int ? MAKEINTRESOURCEW(int_id) : str_id.c_str();
    }
};

struct RawResourceItem {
    ResourceId type;
    ResourceId name;
    WORD lang_id = 0;
    std::vector<uint8_t> raw;
};

struct StringBlockWorkItem {
    WORD block_id = 0;
    WORD lang_id = 0;
    std::vector<uint8_t> raw;
};

struct EnumLangCtx {
    HMODULE mod = nullptr;
    WORD block_id = 0;
    std::vector<StringBlockWorkItem>* out = nullptr;
};

BOOL CALLBACK enum_str_lang_proc(HMODULE hModule, LPCWSTR lpType, LPCWSTR lpName, WORD wLang, LONG_PTR lParam) {
    auto* ctx = reinterpret_cast<EnumLangCtx*>(lParam);
    HRSRC hr = FindResourceExW(hModule, lpType, lpName, wLang);
    if (!hr) return TRUE;
    HGLOBAL hg = LoadResource(hModule, hr);
    if (!hg) return TRUE;
    DWORD sz = SizeofResource(hModule, hr);
    const void* ptr = LockResource(hg);
    if (ptr && sz > 0) {
        StringBlockWorkItem item;
        item.block_id = ctx->block_id;
        item.lang_id = wLang;
        item.raw.resize(sz);
        std::memcpy(item.raw.data(), ptr, sz);
        ctx->out->push_back(std::move(item));
    }
    return TRUE;
}

BOOL CALLBACK enum_str_name_proc(HMODULE hModule, LPCWSTR lpType, LPWSTR lpName, LONG_PTR lParam) {
    if (!IS_INTRESOURCE(lpName)) return TRUE;
    auto* items = reinterpret_cast<std::vector<StringBlockWorkItem>*>(lParam);
    EnumLangCtx ctx{hModule, static_cast<WORD>(reinterpret_cast<uintptr_t>(lpName)), items};
    EnumResourceLanguagesW(hModule, lpType, lpName, enum_str_lang_proc, reinterpret_cast<LONG_PTR>(&ctx));
    return TRUE;
}

ResourceId make_res_id(LPCWSTR p) {
    ResourceId id;
    if (IS_INTRESOURCE(p)) {
        id.is_int = true;
        id.int_id = static_cast<WORD>(reinterpret_cast<uintptr_t>(p));
    } else if (p) {
        id.is_int = false;
        id.str_id = p;
    }
    return id;
}

BOOL CALLBACK enum_all_lang_proc(HMODULE hModule, LPCWSTR lpType, LPCWSTR lpName, WORD wLang, LONG_PTR lParam) {
    auto* out = reinterpret_cast<std::vector<RawResourceItem>*>(lParam);
    HRSRC hr = FindResourceExW(hModule, lpType, lpName, wLang);
    if (!hr) return TRUE;
    HGLOBAL hg = LoadResource(hModule, hr);
    if (!hg) return TRUE;
    DWORD sz = SizeofResource(hModule, hr);
    const void* ptr = LockResource(hg);
    if (ptr && sz > 0) {
        RawResourceItem item;
        item.type = make_res_id(lpType);
        item.name = make_res_id(lpName);
        item.lang_id = wLang;
        item.raw.resize(sz);
        std::memcpy(item.raw.data(), ptr, sz);
        out->push_back(std::move(item));
    }
    return TRUE;
}

BOOL CALLBACK enum_all_name_proc(HMODULE hModule, LPCWSTR lpType, LPWSTR lpName, LONG_PTR lParam) {
    EnumResourceLanguagesW(hModule, lpType, lpName, enum_all_lang_proc, lParam);
    return TRUE;
}

BOOL CALLBACK enum_all_type_proc(HMODULE hModule, LPWSTR lpType, LONG_PTR lParam) {
    // Skip Windows RC-Config ("MUI") resource when rebuilding a modified .mui so UpdateResourceW succeeds
    if (!IS_INTRESOURCE(lpType) && lpType && _wcsicmp(lpType, L"MUI") == 0) {
        return TRUE;
    }
    EnumResourceNamesW(hModule, lpType, enum_all_name_proc, lParam);
    return TRUE;
}

std::wstring get_self_dir_wide() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path().wstring();
}

const wchar_t* shim_dll_name_for_current_build() {
#if defined(_M_ARM64) || defined(__aarch64__)
    return L"langswitch_shim-arm64.dll";
#elif defined(_WIN64)
    return L"langswitch_shim-x64.dll";
#else
    return L"langswitch_shim-x86.dll";
#endif
}

} // namespace

bool compile_mui_from_ini(const std::string& src_mui_path,
                          const std::string& overlay_ini_path,
                          const std::string& out_mui_path,
                          MuiCompileStats& stats_out,
                          const LogCallback& on_log,
                          std::string& error_out) {
    stats_out = {};

    std::ifstream ifs(std::filesystem::path(utf8_to_wide(overlay_ini_path)), std::ios::binary);
    if (!ifs) {
        error_out = "Unable to open .ini overlay: " + overlay_ini_path;
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    StringOverlayTable tbl = parse_string_overlay_ini(ss.str());
    const std::string mod_name = normalize_overlay_module_name(src_mui_path);

    std::wstring wsrc = utf8_to_wide(src_mui_path);
    std::wstring wout = utf8_to_wide(out_mui_path);

    std::error_code ec;
    std::filesystem::path out_p(wout);
    if (out_p.has_parent_path()) {
        std::filesystem::create_directories(out_p.parent_path(), ec);
    }

    if (!CopyFileW(wsrc.c_str(), wout.c_str(), FALSE)) {
        error_out = "CopyFileW failed (" + std::to_string(GetLastError()) + "): " + src_mui_path + " -> " + out_mui_path;
        return false;
    }
    SetFileAttributesW(wout.c_str(), FILE_ATTRIBUTE_NORMAL);

    HMODULE hmod = LoadLibraryExW(wsrc.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!hmod) {
        error_out = "LoadLibraryExW(DATAFILE) failed (" + std::to_string(GetLastError()) + "): " + src_mui_path;
        return false;
    }

    std::vector<StringBlockWorkItem> blocks;
    EnumResourceNamesW(hmod, RT_STRING, enum_str_name_proc, reinterpret_cast<LONG_PTR>(&blocks));
    std::vector<RawResourceItem> all_res;
    EnumResourceTypesW(hmod, enum_all_type_proc, reinterpret_cast<LONG_PTR>(&all_res));
    FreeLibrary(hmod);

    stats_out.blocks_scanned = static_cast<uint32_t>(blocks.size());

    // Precompute patched RT_STRING blocks once
    struct PatchedBlock {
        WORD block_id = 0;
        WORD lang_id = 0;
        std::vector<uint8_t> encoded;
    };
    std::vector<PatchedBlock> patched;
    for (const auto& blk : blocks) {
        std::array<std::u16string, 16> entries;
        if (!decode_rt_string_block(blk.raw, entries)) continue;

        bool dirty = false;
        const uint32_t base_id = (blk.block_id > 0) ? (static_cast<uint32_t>(blk.block_id - 1) * 16u) : 0u;
        for (uint32_t slot = 0; slot < 16; ++slot) {
            const uint32_t str_id = base_id + slot;
            std::optional<std::string> replacement = lookup_overlay_string_by_id(tbl, mod_name, str_id);
            if (!replacement && !entries[slot].empty()) {
                replacement = lookup_overlay_text(tbl, mod_name, u16_to_utf8(entries[slot]));
            }
            if (replacement) {
                entries[slot] = utf8_to_u16(*replacement);
                dirty = true;
                ++stats_out.strings_replaced;
            }
        }
        if (dirty) {
            patched.push_back({blk.block_id, blk.lang_id, encode_rt_string_block(entries)});
        }
    }

    // Pass 1: In-place update (fast path for standard .exe/.dll files without RC-Config MUI lock)
    bool in_place_ok = false;
    DWORD pass1_err = 0;
    {
        HANDLE hupd = BeginUpdateResourceW(wout.c_str(), FALSE);
        if (hupd) {
            bool all_ok = true;
            for (const auto& pb : patched) {
                if (!UpdateResourceW(hupd, RT_STRING, MAKEINTRESOURCEW(pb.block_id), pb.lang_id,
                                     const_cast<uint8_t*>(pb.encoded.data()),
                                     static_cast<DWORD>(pb.encoded.size()))) {
                    pass1_err = GetLastError();
                    all_ok = false;
                    break;
                }
            }
            if (all_ok) {
                if (EndUpdateResourceW(hupd, FALSE)) {
                    in_place_ok = true;
                } else {
                    pass1_err = GetLastError();
                }
            } else {
                EndUpdateResourceW(hupd, TRUE);
            }
        } else {
            pass1_err = GetLastError();
        }
    }

    // Pass 2: Full resource-tree rebuild (required for Microsoft RC-Config .mui files where
    // Windows' UpdateResourceW rejects in-place modification with bDeleteExistingResources=FALSE)
    if (!in_place_ok) {
        CopyFileW(wsrc.c_str(), wout.c_str(), FALSE);
        SetFileAttributesW(wout.c_str(), FILE_ATTRIBUTE_NORMAL);

        HANDLE hupd = BeginUpdateResourceW(wout.c_str(), TRUE);
        if (!hupd) {
            error_out = "BeginUpdateResourceW(rebuild) failed (" + std::to_string(GetLastError()) +
                        ", pass1=" + std::to_string(pass1_err) + ") on " + out_mui_path;
            return false;
        }

        for (const auto& item : all_res) {
            const std::vector<uint8_t>* payload = &item.raw;
            if (item.type.is_int && item.type.int_id == reinterpret_cast<uintptr_t>(RT_STRING) && item.name.is_int) {
                for (const auto& pb : patched) {
                    if (pb.block_id == item.name.int_id && pb.lang_id == item.lang_id) {
                        payload = &pb.encoded;
                        break;
                    }
                }
            }
            if (!UpdateResourceW(hupd, item.type.as_ptr(), item.name.as_ptr(), item.lang_id,
                                 const_cast<uint8_t*>(payload->data()),
                                 static_cast<DWORD>(payload->size()))) {
                DWORD err = GetLastError();
                EndUpdateResourceW(hupd, TRUE);
                error_out = "UpdateResourceW(rebuild) failed (" + std::to_string(err) +
                            ", pass1=" + std::to_string(pass1_err) + ")";
                return false;
            }
        }

        if (!EndUpdateResourceW(hupd, FALSE)) {
            error_out = "EndUpdateResourceW(rebuild) failed (" + std::to_string(GetLastError()) +
                        ", pass1=" + std::to_string(pass1_err) + ")";
            return false;
        }
    }

    if (on_log) {
        on_log("MUI", "Compiled " + out_mui_path + " (" + mod_name + "): scanned " +
                      std::to_string(stats_out.blocks_scanned) + " RT_STRING block(s), replaced " +
                      std::to_string(stats_out.strings_replaced) + " string(s) across " +
                      std::to_string(patched.size()) + " block(s)" +
                      (in_place_ok ? "." : " [RC-Config rebuild]."));
    }
    return true;
}

bool launch_app_with_shim(const std::string& exe_path,
                          const std::string& args,
                          const std::string& overlay_ini_path,
                          bool capture_mode,
                          bool wait_for_exit,
                          const LogCallback& on_log,
                          std::string& error_out) {
    std::filesystem::path shim_path = std::filesystem::path(get_self_dir_wide()) / shim_dll_name_for_current_build();
    std::error_code ec;
    if (!std::filesystem::exists(shim_path, ec)) {
        error_out = "Missing shim DLL beside LangSwitch: " + wide_to_utf8(shim_path.wstring());
        return false;
    }

    std::wstring wexe = utf8_to_wide(exe_path);
    std::wstring wcmd = L"\"" + wexe + L"\"";
    if (!args.empty()) {
        wcmd += L" " + utf8_to_wide(args);
    }

    std::wstring wini_abs = std::filesystem::absolute(std::filesystem::path(utf8_to_wide(overlay_ini_path)), ec).wstring();
    if (wini_abs.empty()) wini_abs = utf8_to_wide(overlay_ini_path);

    static std::mutex env_mu;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    BOOL created = FALSE;
    DWORD last_err = 0;

    {
        std::lock_guard<std::mutex> lk(env_mu);
        if (capture_mode) {
            SetEnvironmentVariableW(L"LANGSWITCH_SHIM_CAPTURE", wini_abs.c_str());
            SetEnvironmentVariableW(L"LANGSWITCH_SHIM_INI", nullptr);
        } else {
            SetEnvironmentVariableW(L"LANGSWITCH_SHIM_INI", wini_abs.c_str());
            SetEnvironmentVariableW(L"LANGSWITCH_SHIM_CAPTURE", nullptr);
        }

        std::vector<wchar_t> cmd_mut(wcmd.begin(), wcmd.end());
        cmd_mut.push_back(L'\0');
        created = CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, FALSE,
                                 CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
        last_err = GetLastError();

        SetEnvironmentVariableW(L"LANGSWITCH_SHIM_INI", nullptr);
        SetEnvironmentVariableW(L"LANGSWITCH_SHIM_CAPTURE", nullptr);
    }

    if (!created) {
        error_out = "CreateProcessW(CREATE_SUSPENDED) failed (" + std::to_string(last_err) + ") for " + exe_path;
        return false;
    }

    const std::wstring wshim = shim_path.wstring();
    const SIZE_T bytes = (wshim.size() + 1) * sizeof(wchar_t);
    LPVOID remote_buf = VirtualAllocEx(pi.hProcess, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote_buf) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        error_out = "VirtualAllocEx failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    bool injected = false;
    if (WriteProcessMemory(pi.hProcess, remote_buf, wshim.c_str(), bytes, nullptr)) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        auto load_lib = k32 ? reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(k32, "LoadLibraryW")) : nullptr;
        if (load_lib) {
            HANDLE hthread = CreateRemoteThread(pi.hProcess, nullptr, 0, load_lib, remote_buf, 0, nullptr);
            if (hthread) {
                WaitForSingleObject(hthread, 5000);
                DWORD mod_exit = 0;
                GetExitCodeThread(hthread, &mod_exit);
                CloseHandle(hthread);
                injected = (mod_exit != 0);
            }
        }
    }
    VirtualFreeEx(pi.hProcess, remote_buf, 0, MEM_RELEASE);

    if (!injected) {
        // Still resume cleanly if arch mismatch (e.g. launching 32-bit app from 64-bit LangSwitch)
        if (on_log) {
            on_log("SHIM", "Warning: shim DLL did not attach (target architecture may differ — match x64/x86 build). Resuming app...");
        }
    } else if (on_log) {
        on_log("SHIM", std::string(capture_mode ? "Capture shim attached -> " : "Overlay shim attached -> ") +
                       exe_path + " (" + overlay_ini_path + ")");
    }

    ResumeThread(pi.hThread);
    if (wait_for_exit) {
        WaitForSingleObject(pi.hProcess, 30000);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return injected;
}

} // namespace ls
