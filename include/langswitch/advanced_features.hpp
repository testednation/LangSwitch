#pragma once

#include "langswitch/net_fe3.hpp"
#include "langswitch/types.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ls {

// --- Split-Language Profiles ("Work vs Personal") ---
struct LanguageProfile {
    std::string name;
    std::string win_bcp47;
    std::string system_locale;
    std::string office_ui;
    std::vector<std::string> office_proofing;
    std::string keyboard_id;
    bool office_follow_windows = true;
};

// --- Orphan Language & Disk Space Reclaimer ---
struct StorageAuditItem {
    std::string category;   // "Cache", "CBS", "Office"
    std::string label;      // e.g. "fr-CA LXP cache"
    std::string path_or_id;
    uint64_t size_bytes = 0;
    bool safe_to_remove = true;
};

// --- Portable .langkit manifest entry ---
struct LangkitFileEntry {
    std::string rel_path;
    std::string sha256_hex;
};

// --- Portable logic helpers (unit-testable on Linux & Windows) ---

// Inbox Windows 10/11 Store/UWP App Package Family Names whose split language packs can be synced Store-free
const std::vector<std::pair<std::string, std::string>>& get_inbox_uwp_apps();

// Filters FE3 download URLs to only split-language resource packages matching target bcp47 (e.g. ".language-fr.")
std::vector<Fe3DownloadFile> filter_uwp_language_split_files(
    const std::vector<Fe3DownloadFile>& files,
    const std::string& bcp47);

// Builds an offline OOBE Panther unattend.xml (International-Core) for WIM / secondary drive pre-localization
std::string build_offline_oobe_unattend_xml(const std::string& bcp47,
                                            const std::string& keyboard_id,
                                            Arch arch);

// Serializes / parses Split-Language Profile JSON
std::string serialize_language_profile(const LanguageProfile& p);
std::optional<LanguageProfile> parse_language_profile(const std::string& json);

// Serializes / parses verified .langkit manifest JSON (with per-file SHA-256 digests)
std::string serialize_langkit_manifest(const std::string& os_build,
                                       const std::string& arch,
                                       const std::string& office_ver,
                                       const std::vector<LangkitFileEntry>& files);
std::vector<LangkitFileEntry> parse_langkit_manifest_files(const std::string& json);

// Official legacy Office 2016/2013 MSI Proofing Tools lookup (x64 & x86)
std::optional<std::string> find_legacy_office_msi_proofing_url(const std::string& culture, Arch arch);

// --- Windows-native advanced operations ---

// 1. Store-free Inbox UWP App language resource sync (Notepad, Paint, Calc, Photos, Snipping Tool, Terminal)
bool sync_inbox_uwp_language_resources(const std::string& bcp47,
                                       const OsInfo& os,
                                       DownloadControl& ctrl,
                                       const ProgressCallback& on_progress,
                                       const LogCallback& on_log,
                                       std::string& error_out);

// 2. Pre-Boot & BitLocker localization (bcdedit locale + bootmgr.efi.mui + winre.wim injection)
bool localize_bootmgr_and_winre(const std::string& bcp47,
                                const OsInfo& os,
                                const LogCallback& on_log,
                                std::string& error_out);

// 3. Post-LCU "Mixed Strings" Auto-Repair (UsoClient / WUA refresh when UBR > 0)
bool repair_post_lcu_mixed_strings(const OsInfo& os,
                                   const LogCallback& on_log,
                                   std::string& error_out);

// 4. Offline Partition or ISO/WIM Pre-Localizer (install.wim or mounted Windows drive E:\)
bool service_offline_wim_or_drive(const std::string& target_path,
                                  uint32_t wim_index,
                                  const std::string& bcp47,
                                  const std::string& cab_path,
                                  std::atomic<bool>& cancel_flag,
                                  const ProgressCallback& on_progress,
                                  const LogCallback& on_log,
                                  std::string& error_out);

// 5. Per-App Language & Legacy Non-Unicode Locale Launcher
bool launch_app_with_language_override(const std::string& exe_path,
                                       const std::string& args,
                                       const std::string& bcp47,
                                       uint32_t legacy_codepage,
                                       const LogCallback& on_log,
                                       std::string& error_out);

// 6. Split-Language Profile persistence (%ProgramData%\LangSwitch\Profiles\)
std::vector<LanguageProfile> list_saved_profiles();
bool save_language_profile(const LanguageProfile& p, std::string& path_out, std::string& error_out);
bool delete_language_profile(const std::string& name, std::string& error_out);

// 7. Orphan Language & Disk Space Audit / Reclaimer
std::vector<StorageAuditItem> audit_language_disk_usage(const OsInfo& os, const OfficeAudit& office);
uint64_t reclaim_orphan_language_storage(const std::vector<StorageAuditItem>& items,
                                         const LogCallback& on_log);

// 8. Office Pro: 1-click "Fix Broken Office Spellcheck" & Legacy MSI Proofing installer
bool repair_office_broken_spellcheck(const OfficeC2RInfo& office,
                                     const LogCallback& on_log,
                                     std::string& error_out);
bool install_legacy_office_msi_proofing(const std::string& culture,
                                        Arch arch,
                                        DownloadControl& ctrl,
                                        const ProgressCallback& on_progress,
                                        const LogCallback& on_log,
                                        std::string& error_out);

// 9. Portable .langkit USB Bundle Exporter / Importer
bool export_langkit_bundle(const std::string& dest_dir,
                           const OsInfo& os,
                           const OfficeAudit& office,
                           const LogCallback& on_log,
                           std::string& error_out);
bool import_langkit_bundle(const std::string& kit_dir,
                           const LogCallback& on_log,
                           std::string& error_out);

// 10. Double-Click .mlc/.langkit & Right-Click .cab/.appx Shell Context Menu Registration
bool register_shell_context_menus(bool enable, const LogCallback& on_log, std::string& error_out);

} // namespace ls
