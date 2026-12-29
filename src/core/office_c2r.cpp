#include "langswitch/office_c2r.hpp"

#include "langswitch/catalog.hpp"
#include "langswitch/os_detect.hpp"
#include "langswitch/xml_builders.hpp"

#include <windows.h>
#include <fdi.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <msi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ls {

namespace {

std::string read_reg_sz_view(HKEY root, const wchar_t* subkey, const wchar_t* value, REGSAM view_flag) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | view_flag, &hkey) != ERROR_SUCCESS) {
        return {};
    }
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(hkey, value, nullptr, &type, nullptr, &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || size == 0) {
        RegCloseKey(hkey);
        return {};
    }
    std::wstring buf(size / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(hkey, value, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &size) != ERROR_SUCCESS) {
        RegCloseKey(hkey);
        return {};
    }
    RegCloseKey(hkey);
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return wide_to_utf8(buf);
}

std::vector<std::string> split_csv(const std::string& csv) {
    std::vector<std::string> out;
    std::stringstream ss(csv);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.front()))) tok.erase(tok.begin());
        while (!tok.empty() && std::isspace(static_cast<unsigned char>(tok.back()))) tok.pop_back();
        if (!tok.empty()) out.push_back(tok);
    }
    return out;
}

// --- Native Windows cabinet.dll FDI extractor (extracts VersionDescriptor.xml in-process) ---

struct FdiExtractContext {
    std::string target_file_lower;
    std::string extracted_path;
};

FNALLOC(fdi_alloc) { return std::malloc(cb); }
FNFREE(fdi_free)   { std::free(pv); }
FNOPEN(fdi_open)   { return _open(pszFile, oflag, pmode); }
FNREAD(fdi_read)   { return static_cast<UINT>(_read(static_cast<int>(hf), pv, cb)); }
FNWRITE(fdi_write) { return static_cast<UINT>(_write(static_cast<int>(hf), pv, cb)); }
FNCLOSE(fdi_close) { return _close(static_cast<int>(hf)); }
FNSEEK(fdi_seek)   { return _lseek(static_cast<int>(hf), dist, seektype); }

FNFDINOTIFY(fdi_notify) {
    auto* ctx = static_cast<FdiExtractContext*>(pfdin->pv);
    switch (fdint) {
        case fdintCOPY_FILE: {
            if (!ctx || !pfdin->psz1) return 0;
            std::string name = pfdin->psz1;
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            if (lower.find(ctx->target_file_lower) != std::string::npos) {
                std::filesystem::path out = std::filesystem::temp_directory_path() / ("ls_" + name);
                ctx->extracted_path = out.string();
                return _open(ctx->extracted_path.c_str(), _O_BINARY | _O_CREAT | _O_WRONLY | _O_TRUNC, _S_IREAD | _S_IWRITE);
            }
            return 0; // Skip other files in CAB
        }
        case fdintCLOSE_FILE_INFO: {
            _close(static_cast<int>(pfdin->hf));
            return TRUE;
        }
        default:
            return 0;
    }
}

bool extract_text_file_from_cab(const std::string& cab_path,
                                const std::string& target_filename,
                                std::string& content_out,
                                std::string& error_out) {
    ERF erf{};
    HFDI hfdi = FDICreate(fdi_alloc, fdi_free, fdi_open, fdi_read, fdi_write, fdi_close, fdi_seek, cpuUNKNOWN, &erf);
    if (!hfdi) {
        error_out = "FDICreate failed";
        return false;
    }

    std::filesystem::path p(cab_path);
    std::string dir = p.parent_path().string();
    if (!dir.empty() && dir.back() != '\\') dir.push_back('\\');
    std::string fname = p.filename().string();

    FdiExtractContext ctx;
    ctx.target_file_lower = target_filename;
    std::transform(ctx.target_file_lower.begin(), ctx.target_file_lower.end(), ctx.target_file_lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    BOOL ok = FDICopy(hfdi, const_cast<char*>(fname.c_str()), const_cast<char*>(dir.c_str()),
                      0, fdi_notify, nullptr, &ctx);
    FDIDestroy(hfdi);

    if (!ok || ctx.extracted_path.empty()) {
        error_out = "FDICopy did not extract " + target_filename + " from " + cab_path;
        return false;
    }

    std::ifstream ifs(ctx.extracted_path, std::ios::binary);
    std::ostringstream ss;
    ss << ifs.rdbuf();
    content_out = ss.str();
    ifs.close();

    std::error_code ec;
    std::filesystem::remove(ctx.extracted_path, ec);
    return !content_out.empty();
}

bool run_c2r_process(const std::string& exe_path, const std::string& args, DWORD& exit_code_out, std::string& error_out) {
    std::wstring cmd = L"\"" + utf8_to_wide(exe_path) + L"\" " + utf8_to_wide(args);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error_out = "Failed to start OfficeClickToRun.exe (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exit_code_out);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

} // namespace

OfficeAudit detect_office_audit() {
    OfficeAudit audit;
    const wchar_t* kCfgKey = L"SOFTWARE\\Microsoft\\Office\\ClickToRun\\Configuration";

    for (REGSAM view : {REGSAM(KEY_WOW64_64KEY), REGSAM(KEY_WOW64_32KEY)}) {
        std::string ver = read_reg_sz_view(HKEY_LOCAL_MACHINE, kCfgKey, L"VersionToReport", view);
        if (ver.empty()) continue;

        audit.c2r.installed = true;
        audit.c2r.version = ver;
        audit.c2r.platform = read_reg_sz_view(HKEY_LOCAL_MACHINE, kCfgKey, L"Platform", view);
        audit.c2r.cdn_base_url = read_reg_sz_view(HKEY_LOCAL_MACHINE, kCfgKey, L"CDNBaseUrl", view);
        audit.c2r.channel_name = office_channel_name_from_cdn_url(audit.c2r.cdn_base_url);
        audit.c2r.client_culture = read_reg_sz_view(HKEY_LOCAL_MACHINE, kCfgKey, L"ClientCulture", view);
        audit.c2r.product_release_ids = split_csv(read_reg_sz_view(HKEY_LOCAL_MACHINE, kCfgKey, L"ProductReleaseIds", view));

        // Enumerate installed cultures (e.g. O365ProPlusRetail.Culture / ClientCulture)
        if (!audit.c2r.client_culture.empty()) {
            audit.c2r.installed_cultures.push_back(audit.c2r.client_culture);
        }
        HKEY hkey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kCfgKey, 0, KEY_READ | view, &hkey) == ERROR_SUCCESS) {
            wchar_t vname[256];
            BYTE vdata[1024];
            DWORD idx = 0;
            while (true) {
                DWORD vname_len = 256, vdata_len = sizeof(vdata), vtype = 0;
                if (RegEnumValueW(hkey, idx++, vname, &vname_len, nullptr, &vtype, vdata, &vdata_len) != ERROR_SUCCESS) break;
                std::string name_utf8 = wide_to_utf8(vname);
                if (vtype == REG_SZ && name_utf8.find(".Culture") != std::string::npos) {
                    std::wstring ws(reinterpret_cast<wchar_t*>(vdata));
                    for (const auto& c : split_csv(wide_to_utf8(ws))) {
                        bool dup = false;
                        for (const auto& ex : audit.c2r.installed_cultures) {
                            if (_stricmp(ex.c_str(), c.c_str()) == 0) { dup = true; break; }
                        }
                        if (!dup) audit.c2r.installed_cultures.push_back(c);
                    }
                }
            }
            RegCloseKey(hkey);
        }

        audit.c2r.executing_scenario = read_reg_sz_view(
            HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Office\\ClickToRun", L"ExecutingScenario", view);

        // Locate OfficeClickToRun.exe on disk
        const char* candidates[] = {
            "C:\\Program Files\\Common Files\\Microsoft Shared\\ClickToRun\\OfficeClickToRun.exe",
            "C:\\Program Files (x86)\\Common Files\\Microsoft Shared\\ClickToRun\\OfficeClickToRun.exe"
        };
        for (const char* cand : candidates) {
            if (std::filesystem::exists(cand)) {
                audit.c2r.click_to_run_exe = cand;
                break;
            }
        }
        break;
    }

    // Read HKCU FollowSystemUI preference
    DWORD follow = 1, sz = sizeof(follow);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Office\\16.0\\Common\\LanguageResources",
                     L"FollowSystemUI", RRF_RT_REG_DWORD, nullptr, &follow, &sz) == ERROR_SUCCESS) {
        audit.c2r.follow_system_ui = (follow != 0);
    }

    // Legacy Office MSI detection via msi.dll
    wchar_t prod_code[39]{};
    for (DWORD idx = 0; MsiEnumProductsW(idx, prod_code) == ERROR_SUCCESS; ++idx) {
        wchar_t name[256]{};
        DWORD nlen = 256;
        if (MsiGetProductInfoW(prod_code, INSTALLPROPERTY_INSTALLEDPRODUCTNAME, name, &nlen) == ERROR_SUCCESS) {
            std::string n = wide_to_utf8(name);
            if (n.find("Microsoft Office") != std::string::npos &&
                (n.find("2013") != std::string::npos || n.find("2016") != std::string::npos)) {
                wchar_t ver[64]{};
                DWORD vlen = 64;
                MsiGetProductInfoW(prod_code, INSTALLPROPERTY_VERSIONSTRING, ver, &vlen);
                audit.legacy_msi.push_back({wide_to_utf8(prod_code), n, wide_to_utf8(ver)});
            }
        }
    }

    return audit;
}

std::vector<std::string> find_running_office_apps() {
    static const wchar_t* kOfficeExes[] = {
        L"WINWORD.EXE", L"EXCEL.EXE", L"POWERPNT.EXE", L"OUTLOOK.EXE",
        L"VISIO.EXE", L"WINPROJ.EXE", L"ONENOTE.EXE", L"MSACCESS.EXE"
    };
    std::vector<std::string> found;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return found;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            for (const wchar_t* target : kOfficeExes) {
                if (_wcsicmp(pe.szExeFile, target) == 0) {
                    std::string s = wide_to_utf8(pe.szExeFile);
                    if (std::find(found.begin(), found.end(), s) == found.end()) {
                        found.push_back(s);
                    }
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool download_office_language_inline(const OfficeC2RInfo& office,
                                     const LanguageCatalogItem& lang,
                                     bool proofing_only,
                                     DownloadControl& ctrl,
                                     std::string& cache_root_out,
                                     const ProgressCallback& on_progress,
                                     const LogCallback& on_log,
                                     std::string& error_out) {
    if (!office.installed || office.cdn_base_url.empty()) {
        error_out = "Office Click-to-Run CDNBaseUrl is unavailable";
        return false;
    }

    OfficeC2RInfo active_office = office;
    auto deltas = build_office_language_delta_files(active_office, lang.office_culture, lang.lcid, proofing_only);
    if (deltas.empty()) {
        error_out = "Failed to compute Office C2R delta files";
        return false;
    }

    const std::filesystem::path root = std::filesystem::path(get_cache_root_dir()) / "Office" / active_office.version;
    cache_root_out = root.string();

    // Smart Build Fast-Forward: if pinned v64_<ver>.cab is pruned from CDN (404), fetch unpinned v64.cab/v32.cab
    // to discover the latest channel build and fast-forward + add language in one seamless step.
    {
        std::filesystem::path vcab_dest = root / "Office" / "Data" / deltas[0].relative_path;
        auto probe = download_file_inline("OFFICE:" + lang.office_culture, deltas[0].url, vcab_dest.string(), ctrl, on_progress);
        if (!probe.ok) {
            const bool is_x86 = (_stricmp(active_office.platform.c_str(), "x86") == 0);
            std::string base = active_office.cdn_base_url;
            while (!base.empty() && base.back() == '/') base.pop_back();
            std::string latest_cab_name = is_x86 ? "v32.cab" : "v64.cab";
            std::string latest_url = base + "/office/data/" + latest_cab_name;
            std::filesystem::path latest_dest = std::filesystem::temp_directory_path() / ("ls_" + latest_cab_name);
            if (on_log) on_log("OFFICE", "Pinned build " + active_office.version + " unavailable on CDN; fast-forwarding via " + latest_cab_name + "...");
            auto dl_latest = download_file_inline("OFFICE:" + lang.office_culture, latest_url, latest_dest.string(), ctrl, on_progress);
            if (!dl_latest.ok) {
                error_out = "Office CDN fast-forward failed: " + dl_latest.error;
                return false;
            }
            std::string vd_xml, cab_err;
            if (extract_text_file_from_cab(latest_dest.string(), "VersionDescriptor.xml", vd_xml, cab_err)) {
                if (auto newest = parse_office_version_descriptor(vd_xml)) {
                    if (on_log) on_log("OFFICE", "Fast-forwarding Office target build -> " + *newest);
                    active_office.version = *newest;
                    deltas = build_office_language_delta_files(active_office, lang.office_culture, lang.lcid, proofing_only);
                    cache_root_out = (std::filesystem::path(get_cache_root_dir()) / "Office" / active_office.version).string();
                }
            }
        }
    }

    const std::filesystem::path final_root(cache_root_out);
    for (size_t i = 0; i < deltas.size(); ++i) {
        const auto& d = deltas[i];
        std::filesystem::path dest = final_root / "Office" / "Data" / d.relative_path;
        if (std::filesystem::exists(dest) && std::filesystem::file_size(dest) > 0) continue;
        if (on_log) on_log("OFFICE", "Inline download: " + d.file_name + " (" + d.url + ")");

        auto dl = download_file_inline("OFFICE:" + lang.office_culture, d.url, dest.string(), ctrl, on_progress);
        if (!dl.ok) {
            if (!d.required) {
                if (on_log) on_log("OFFICE", "Optional file skipped: " + d.file_name);
                continue;
            }
            error_out = "Failed downloading " + d.file_name + ": " + dl.error;
            return false;
        }

        // Verify VersionDescriptor.xml inside v64_<ver>.cab / v32_<ver>.cab using cabinet.dll FDI
        if (i == 0 && d.file_name.rfind("v", 0) == 0) {
            std::string vd_xml, cab_err;
            if (extract_text_file_from_cab(dest.string(), "VersionDescriptor.xml", vd_xml, cab_err)) {
                auto build = parse_office_version_descriptor(vd_xml);
                if (build && on_log) {
                    on_log("OFFICE", "Verified VersionDescriptor.xml -> Build " + *build);
                }
            }
        }
    }
    return true;
}

bool install_office_language_from_cache(const OfficeC2RInfo& office,
                                        const std::string& cache_root,
                                        const std::string& culture,
                                        bool proofing_only,
                                        bool force_app_shutdown,
                                        const LogCallback& on_log,
                                        std::string& error_out) {
    if (office.click_to_run_exe.empty()) {
        error_out = "OfficeClickToRun.exe not found on this machine";
        return false;
    }
    if (!office.executing_scenario.empty()) {
        error_out = "Office Click-to-Run is currently busy (" + office.executing_scenario + "). Wait for the active update to finish.";
        return false;
    }

    const std::string args = build_office_c2r_add_cmdline(office, cache_root, culture, proofing_only, force_app_shutdown);
    if (on_log) on_log("C2R", "Executing: OfficeClickToRun.exe " + args);

    DWORD exit_code = 0;
    if (!run_c2r_process(office.click_to_run_exe, args, exit_code, error_out)) {
        return false;
    }
    if (exit_code != 0) {
        error_out = "OfficeClickToRun.exe exited with code " + std::to_string(exit_code);
        return false;
    }
    return true;
}

bool remove_office_language(const OfficeC2RInfo& office,
                            const std::string& culture,
                            bool force_app_shutdown,
                            const LogCallback& on_log,
                            std::string& error_out) {
    if (office.click_to_run_exe.empty()) {
        error_out = "OfficeClickToRun.exe not found";
        return false;
    }
    for (const auto& pid : office.product_release_ids) {
        std::string args = build_office_c2r_remove_cmdline(pid, culture, force_app_shutdown);
        if (on_log) on_log("C2R", "Removing " + culture + " from " + pid + "...");
        DWORD exit_code = 0;
        if (!run_c2r_process(office.click_to_run_exe, args, exit_code, error_out)) return false;
        if (exit_code != 0) {
            error_out = "OfficeClickToRun.exe remove exited with " + std::to_string(exit_code);
            return false;
        }
    }
    return true;
}

bool set_office_language_preferences(const std::string& culture,
                                     bool follow_system_ui,
                                     std::string& error_out) {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Office\\16.0\\Common\\LanguageResources",
                        0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        error_out = "Unable to open HKCU Office LanguageResources key";
        return false;
    }
    DWORD follow_dw = follow_system_ui ? 1u : 0u;
    RegSetValueExW(hkey, L"FollowSystemUI", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&follow_dw), sizeof(follow_dw));

    if (!culture.empty()) {
        std::wstring wc = utf8_to_wide(culture);
        RegSetValueExW(hkey, L"UILanguageTag", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(wc.c_str()),
                       static_cast<DWORD>((wc.size() + 1) * sizeof(wchar_t)));
        RegSetValueExW(hkey, L"PreferredEditingLanguage", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(wc.c_str()),
                       static_cast<DWORD>((wc.size() + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(hkey);
    return true;
}

} // namespace ls
