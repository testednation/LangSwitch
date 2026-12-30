#include "langswitch/dism_engine.hpp"
#include "langswitch/os_detect.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>

namespace ls {

namespace {

// ABI-matched DismApi.dll C types (zero ADK header dependency)
using DismSession = UINT;
constexpr const wchar_t* kDismOnlineImage = L"DISM_{53BFAE52-B167-4E2F-A258-0A37B57FF845}";
constexpr UINT kDismLogErrorsWarningsInfo = 2;
constexpr DWORD kDismMountReadWrite = 0x00000000;
constexpr DWORD kDismCommitImage = 0x00008000;
constexpr DWORD kDismDiscardImage = 0x00004000;

using DismProgressCallbackFn = void(CALLBACK*)(UINT Current, UINT Total, PVOID UserData);

enum DismPackageIdentifier : UINT {
    DismPackageNone = 0,
    DismPackageName = 1,
    DismPackagePath = 2
};

enum DismPackageFeatureState : UINT {
    DismStateNotPresent = 0,
    DismStateUninstallPending = 1,
    DismStateStaged = 2,
    DismStateRemoved = 3,
    DismStateInstalled = 4,
    DismStateInstallPending = 5,
    DismStateSuperseded = 6,
    DismStatePartiallyInstalled = 7
};

#pragma pack(push, 1)
struct DismPackageRaw {
    PCWSTR PackageName;
    DismPackageFeatureState PackageState;
    UINT ReleaseType;
    SYSTEMTIME InstallTime;
};
#pragma pack(pop)

using FnDismInitialize = HRESULT(WINAPI*)(UINT, PCWSTR, PCWSTR);
using FnDismShutdown = HRESULT(WINAPI*)();
using FnDismOpenSession = HRESULT(WINAPI*)(PCWSTR, PCWSTR, PCWSTR, DismSession*);
using FnDismCloseSession = HRESULT(WINAPI*)(DismSession);
using FnDismDelete = HRESULT(WINAPI*)(VOID*);
using FnDismGetPackages = HRESULT(WINAPI*)(DismSession, DismPackageRaw**, UINT*);
using FnDismAddPackage = HRESULT(WINAPI*)(DismSession, PCWSTR, BOOL, BOOL, HANDLE, DismProgressCallbackFn, PVOID);
using FnDismRemovePackage = HRESULT(WINAPI*)(DismSession, PCWSTR, DismPackageIdentifier, HANDLE, DismProgressCallbackFn, PVOID);
using FnDismAddCapability = HRESULT(WINAPI*)(DismSession, PCWSTR, BOOL, PCWSTR*, UINT, HANDLE, DismProgressCallbackFn, PVOID);
using FnDismMountImage = HRESULT(WINAPI*)(PCWSTR, PCWSTR, UINT, PCWSTR, UINT, DWORD, HANDLE, DismProgressCallbackFn, PVOID);
using FnDismUnmountImage = HRESULT(WINAPI*)(PCWSTR, DWORD, HANDLE, DismProgressCallbackFn, PVOID);

struct ProgressCtx {
    std::string stage;
    std::string label;
    const ProgressCallback* cb = nullptr;
    std::atomic<bool>* cancel = nullptr;
    HANDLE cancel_event = nullptr;
};

void CALLBACK dism_progress_trampoline(UINT current, UINT total, PVOID user_data) {
    auto* ctx = static_cast<ProgressCtx*>(user_data);
    if (!ctx) return;
    if (ctx->cancel && ctx->cancel->load() && ctx->cancel_event) {
        SetEvent(ctx->cancel_event);
    }
    if (ctx->cb && *ctx->cb) {
        ProgressEvent ev;
        ev.tag = "GLOBAL";
        ev.stage = ctx->stage;
        ev.percent = (total > 0) ? static_cast<int>((current * 100) / total) : 0;
        ev.message = ctx->label + " (" + std::to_string(ev.percent) + "%)";
        (*ctx->cb)(ev);
    }
}

bool run_process_wait(const std::wstring& cmdline, DWORD& exit_code_out, std::string& output_out, std::string& error_out) {
    output_out.clear();
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE h_read = nullptr, h_write = nullptr;
    CreatePipe(&h_read, &h_write, &sa, 0);
    if (h_read) SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (h_write) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = h_write;
        si.hStdError = h_write;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, h_write ? TRUE : FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        if (h_read) CloseHandle(h_read);
        if (h_write) CloseHandle(h_write);
        error_out = "CreateProcessW failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (h_write) CloseHandle(h_write);

    if (h_read) {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(h_read, buf, sizeof(buf), &got, nullptr) && got > 0) {
            if (output_out.size() < 32768) {
                output_out.append(buf, got);
            }
        }
        CloseHandle(h_read);
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exit_code_out);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

std::string summarize_proc_output(const std::string& raw) {
    std::string out;
    out.reserve(std::min<size_t>(raw.size(), 400));
    for (char c : raw) {
        if (c == '\r' || c == '\n' || c == '\t') {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
        } else if (static_cast<unsigned char>(c) >= 32) {
            out.push_back(c);
        }
        if (out.size() >= 360) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::wstring ps_single_quote(const std::string& s) {
    std::string esc;
    esc.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\'') esc += "''";
        else esc.push_back(c);
    }
    return utf8_to_wide(esc);
}

} // namespace

struct DismEngine::Impl {
    HMODULE dll = nullptr;
    bool initialized = false;
    DismSession session = 0;

    FnDismInitialize pInit = nullptr;
    FnDismShutdown pShutdown = nullptr;
    FnDismOpenSession pOpenSession = nullptr;
    FnDismCloseSession pCloseSession = nullptr;
    FnDismDelete pDelete = nullptr;
    FnDismGetPackages pGetPackages = nullptr;
    FnDismAddPackage pAddPackage = nullptr;
    FnDismRemovePackage pRemovePackage = nullptr;
    FnDismAddCapability pAddCapability = nullptr;
    FnDismMountImage pMountImage = nullptr;
    FnDismUnmountImage pUnmountImage = nullptr;
};

DismEngine::~DismEngine() {
    shutdown();
}

bool DismEngine::initialize(std::string& error_out) {
    if (impl_ && impl_->initialized) return true;
    impl_ = new Impl();
    impl_->dll = LoadLibraryExW(L"DismApi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!impl_->dll) {
        error_out = "Failed to load DismApi.dll (" + std::to_string(GetLastError()) +
                    "). Ensure LangSwitch bitness matches Windows architecture.";
        delete impl_;
        impl_ = nullptr;
        return false;
    }

    auto load = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(impl_->dll, name));
    };
    load(impl_->pInit, "DismInitialize");
    load(impl_->pShutdown, "DismShutdown");
    load(impl_->pOpenSession, "DismOpenSession");
    load(impl_->pCloseSession, "DismCloseSession");
    load(impl_->pDelete, "DismDelete");
    load(impl_->pGetPackages, "DismGetPackages");
    load(impl_->pAddPackage, "DismAddPackage");
    load(impl_->pRemovePackage, "DismRemovePackage");
    load(impl_->pAddCapability, "DismAddCapability");
    load(impl_->pMountImage, "DismMountImage");
    load(impl_->pUnmountImage, "DismUnmountImage");

    if (!impl_->pInit || !impl_->pShutdown || !impl_->pOpenSession || !impl_->pCloseSession) {
        error_out = "DismApi.dll is missing required core exports";
        shutdown();
        return false;
    }

    HRESULT hr = impl_->pInit(kDismLogErrorsWarningsInfo, nullptr, nullptr);
    if (FAILED(hr)) {
        error_out = "DismInitialize failed (HRESULT 0x" + std::to_string(static_cast<unsigned long>(hr)) + ")";
        shutdown();
        return false;
    }
    impl_->initialized = true;
    return true;
}

void DismEngine::shutdown() {
    if (!impl_) return;
    close_session();
    if (impl_->initialized && impl_->pShutdown) {
        impl_->pShutdown();
    }
    if (impl_->dll) FreeLibrary(impl_->dll);
    delete impl_;
    impl_ = nullptr;
}

bool DismEngine::open_online_session(std::string& error_out) {
    if (!impl_ || !impl_->initialized) {
        error_out = "DismEngine not initialized";
        return false;
    }
    close_session();
    HRESULT hr = impl_->pOpenSession(kDismOnlineImage, nullptr, nullptr, &impl_->session);
    if (FAILED(hr)) {
        error_out = "DismOpenSession(online) failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

bool DismEngine::open_offline_session(const std::string& mount_dir, std::string& error_out) {
    if (!impl_ || !impl_->initialized) {
        error_out = "DismEngine not initialized";
        return false;
    }
    close_session();
    std::wstring wdir = utf8_to_wide(mount_dir);
    HRESULT hr = impl_->pOpenSession(wdir.c_str(), nullptr, nullptr, &impl_->session);
    if (FAILED(hr)) {
        error_out = "DismOpenSession(offline) failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

void DismEngine::close_session() {
    if (impl_ && impl_->session != 0 && impl_->pCloseSession) {
        impl_->pCloseSession(impl_->session);
        impl_->session = 0;
    }
}

bool DismEngine::list_packages(std::vector<DismPackageSummary>& out, std::string& error_out) {
    out.clear();
    if (!impl_ || impl_->session == 0 || !impl_->pGetPackages) {
        error_out = "No open DISM session";
        return false;
    }
    DismPackageRaw* pkgs = nullptr;
    UINT count = 0;
    HRESULT hr = impl_->pGetPackages(impl_->session, &pkgs, &count);
    if (FAILED(hr)) {
        error_out = "DismGetPackages failed";
        return false;
    }
    for (UINT i = 0; i < count; ++i) {
        DismPackageSummary s;
        if (pkgs[i].PackageName) s.package_name = wide_to_utf8(pkgs[i].PackageName);
        s.package_state = static_cast<uint32_t>(pkgs[i].PackageState);
        out.push_back(std::move(s));
    }
    if (pkgs && impl_->pDelete) impl_->pDelete(pkgs);
    return true;
}

std::string DismEngine::find_language_pack_package(const std::string& bcp47, std::string& error_out) {
    std::vector<DismPackageSummary> pkgs;
    if (!list_packages(pkgs, error_out)) return {};

    std::string needle = bcp47;
    std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });

    for (const auto& p : pkgs) {
        if (p.package_state != DismStateInstalled && p.package_state != DismStateInstallPending) continue;
        std::string lower = p.package_name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (lower.find("client-languagepack-package") != std::string::npos &&
            lower.find("~" + needle + "~") != std::string::npos) {
            return p.package_name;
        }
    }
    return {};
}

bool DismEngine::add_package(const std::string& cab_path,
                             std::atomic<bool>* cancel_flag,
                             const ProgressCallback& on_progress,
                             std::string& error_out) {
    if (!impl_ || impl_->session == 0 || !impl_->pAddPackage) {
        error_out = "DISM AddPackage unavailable";
        return false;
    }
    HANDLE hCancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ProgressCtx ctx{"DISM", "Installing CBS package", &on_progress, cancel_flag, hCancel};
    std::wstring wcab = utf8_to_wide(cab_path);
    HRESULT hr = impl_->pAddPackage(impl_->session, wcab.c_str(), FALSE, FALSE, hCancel, dism_progress_trampoline, &ctx);
    CloseHandle(hCancel);

    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_SUCCESS_REBOOT_REQUIRED)) {
        error_out = "DismAddPackage failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

bool DismEngine::remove_package_by_name(const std::string& package_name,
                                        std::atomic<bool>* cancel_flag,
                                        const ProgressCallback& on_progress,
                                        std::string& error_out) {
    if (!impl_ || impl_->session == 0 || !impl_->pRemovePackage) {
        error_out = "DISM RemovePackage unavailable";
        return false;
    }
    HANDLE hCancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ProgressCtx ctx{"DISM", "Removing previous CBS language pack", &on_progress, cancel_flag, hCancel};
    std::wstring wname = utf8_to_wide(package_name);
    HRESULT hr = impl_->pRemovePackage(impl_->session, wname.c_str(), DismPackageName, hCancel, dism_progress_trampoline, &ctx);
    CloseHandle(hCancel);

    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_SUCCESS_REBOOT_REQUIRED)) {
        error_out = "DismRemovePackage failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

bool DismEngine::add_capability(const std::string& capability_name,
                                const std::string& optional_source_dir,
                                std::atomic<bool>* cancel_flag,
                                const ProgressCallback& on_progress,
                                std::string& error_out) {
    if (!impl_ || impl_->session == 0 || !impl_->pAddCapability) {
        error_out = "DismAddCapability not supported on this Windows version (requires Win10+)";
        return false;
    }
    HANDLE hCancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ProgressCtx ctx{"FOD", "Installing " + capability_name, &on_progress, cancel_flag, hCancel};
    std::wstring wcap = utf8_to_wide(capability_name);
    std::wstring wsrc = utf8_to_wide(optional_source_dir);
    PCWSTR src_ptr = wsrc.empty() ? nullptr : wsrc.c_str();
    HRESULT hr = impl_->pAddCapability(
        impl_->session, wcap.c_str(),
        FALSE,
        src_ptr ? &src_ptr : nullptr,
        src_ptr ? 1u : 0u,
        hCancel, dism_progress_trampoline, &ctx);
    CloseHandle(hCancel);

    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_SUCCESS_REBOOT_REQUIRED)) {
        error_out = "DismAddCapability(" + capability_name + ") failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

bool DismEngine::add_provisioned_lxp(const std::string& appx_path,
                                     const std::string& license_xml_path,
                                     const LogCallback& on_log,
                                     std::string& error_out) {
    std::wstring cmd = L"dism.exe /Online /Add-ProvisionedAppxPackage /PackagePath:\"" + utf8_to_wide(appx_path) + L"\"";
    if (!license_xml_path.empty()) {
        cmd += L" /LicensePath:\"" + utf8_to_wide(license_xml_path) + L"\"";
    } else {
        cmd += L" /SkipLicense";
    }
    if (on_log) on_log("LXP", "Provisioning Store-free LXP for all users: " + appx_path);
    DWORD exit_code = 0;
    std::string out;
    if (!run_process_wait(cmd, exit_code, out, error_out)) return false;
    std::string summary = summarize_proc_output(out);
    if (exit_code != 0 && exit_code != ERROR_SUCCESS_REBOOT_REQUIRED) {
        error_out = "dism.exe /Add-ProvisionedAppxPackage exited with " + std::to_string(exit_code) +
                    (summary.empty() ? "" : (": " + summary));
        return false;
    }
    if (on_log) on_log("LXP", "Provisioned LXP cleanly (exit " + std::to_string(exit_code) + ").");
    return true;
}

bool DismEngine::register_user_lxp(const std::string& appx_path,
                                   const LogCallback& on_log,
                                   std::string& error_out) {
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
                       L"$ErrorActionPreference='Stop'; Add-AppxPackage -Path '" +
                       ps_single_quote(appx_path) + L"'\"";
    if (on_log) on_log("LXP", "Registering LXP for current user via Add-AppxPackage: " + appx_path);
    DWORD exit_code = 0;
    std::string out;
    if (!run_process_wait(cmd, exit_code, out, error_out)) return false;
    std::string summary = summarize_proc_output(out);
    if (exit_code != 0) {
        error_out = "Add-AppxPackage exited with " + std::to_string(exit_code) +
                    (summary.empty() ? "" : (": " + summary));
        return false;
    }
    if (on_log) on_log("LXP", "Registered LXP for active user cleanly.");
    return true;
}

bool DismEngine::install_windows_language_ps(const std::string& bcp47,
                                             bool copy_to_settings,
                                             const LogCallback& on_log,
                                             std::string& error_out) {
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \""
                       L"$ErrorActionPreference='Stop'; "
                       L"if (-not (Get-Command Install-Language -ErrorAction SilentlyContinue)) { exit 99 }; "
                       L"Install-Language -Language '" + ps_single_quote(bcp47) + L"'" +
                       (copy_to_settings ? L" -CopyToSettings" : L"") + L"\"";
    if (on_log) on_log("WIN11", "Running Windows Install-Language -Language " + bcp47 + "...");
    DWORD exit_code = 0;
    std::string out;
    if (!run_process_wait(cmd, exit_code, out, error_out)) return false;
    std::string summary = summarize_proc_output(out);
    if (exit_code != 0) {
        error_out = "Install-Language exited with " + std::to_string(exit_code) +
                    (summary.empty() ? "" : (": " + summary));
        return false;
    }
    if (on_log) on_log("WIN11", "Install-Language succeeded for " + bcp47 + ".");
    return true;
}

bool DismEngine::mount_image(const std::string& wim_path,
                             uint32_t image_index,
                             const std::string& mount_dir,
                             std::string& error_out) {
    if (!impl_ || !impl_->initialized || !impl_->pMountImage) {
        error_out = "DismMountImage unavailable";
        return false;
    }
    std::wstring wwim = utf8_to_wide(wim_path);
    std::wstring wdir = utf8_to_wide(mount_dir);
    HRESULT hr = impl_->pMountImage(wwim.c_str(), wdir.c_str(), image_index, nullptr, 1, kDismMountReadWrite, nullptr, nullptr, nullptr);
    if (FAILED(hr)) {
        error_out = "DismMountImage failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

bool DismEngine::unmount_image(const std::string& mount_dir, bool commit, std::string& error_out) {
    if (!impl_ || !impl_->initialized || !impl_->pUnmountImage) {
        error_out = "DismUnmountImage unavailable";
        return false;
    }
    std::wstring wdir = utf8_to_wide(mount_dir);
    HRESULT hr = impl_->pUnmountImage(wdir.c_str(), commit ? kDismCommitImage : kDismDiscardImage, nullptr, nullptr, nullptr);
    if (FAILED(hr)) {
        error_out = "DismUnmountImage failed (HRESULT " + std::to_string(static_cast<long>(hr)) + ")";
        return false;
    }
    return true;
}

} // namespace ls
