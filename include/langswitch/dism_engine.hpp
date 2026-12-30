#pragma once

#include "langswitch/types.hpp"

#include <atomic>
#include <string>
#include <vector>

namespace ls {

struct DismPackageSummary {
    std::string package_name;
    std::string release_type;
    uint32_t package_state = 0;
};

struct DismCapabilitySummary {
    std::string name;
    uint32_t state = 0;
};

// Dynamic wrapper around DismApi.dll (no static link dependency on Windows ADK).
class DismEngine {
public:
    DismEngine() = default;
    ~DismEngine();

    DismEngine(const DismEngine&) = delete;
    DismEngine& operator=(const DismEngine&) = delete;

    bool initialize(std::string& error_out);
    void shutdown();

    bool open_online_session(std::string& error_out);
    bool open_offline_session(const std::string& mount_dir, std::string& error_out);
    void close_session();

    bool list_packages(std::vector<DismPackageSummary>& out, std::string& error_out);
    bool add_package(const std::string& cab_path,
                     std::atomic<bool>* cancel_flag,
                     const ProgressCallback& on_progress,
                     std::string& error_out);
    bool remove_package_by_name(const std::string& package_name,
                                std::atomic<bool>* cancel_flag,
                                const ProgressCallback& on_progress,
                                std::string& error_out);

    bool add_capability(const std::string& capability_name,
                        const std::string& optional_source_dir,
                        std::atomic<bool>* cancel_flag,
                        const ProgressCallback& on_progress,
                        std::string& error_out);

    // Provisions an LXP .appx/.msix Store-free for all users (dism.exe /Add-ProvisionedAppxPackage).
    bool add_provisioned_lxp(const std::string& appx_path,
                             const std::string& license_xml_path,
                             const LogCallback& on_log,
                             std::string& error_out);

    // Registers an LXP .appx/.msix immediately for the active user via Add-AppxPackage.
    bool register_user_lxp(const std::string& appx_path,
                           const LogCallback& on_log,
                           std::string& error_out);

    // Windows 11 22H2+ native fallback: Install-Language -Language <bcp47> (LanguagePackManagement module).
    bool install_windows_language_ps(const std::string& bcp47,
                                     bool copy_to_settings,
                                     const LogCallback& on_log,
                                     std::string& error_out);

    // Mount / unmount offline WIM (for WinRE or install.wim pre-localization).
    bool mount_image(const std::string& wim_path,
                     uint32_t image_index,
                     const std::string& mount_dir,
                     std::string& error_out);
    bool unmount_image(const std::string& mount_dir, bool commit, std::string& error_out);

    // Finds installed CBS Client-LanguagePack package identity for a BCP-47 tag (e.g. "en-US").
    std::string find_language_pack_package(const std::string& bcp47, std::string& error_out);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace ls
