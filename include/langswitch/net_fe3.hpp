#pragma once

#include "langswitch/types.hpp"
#include "langswitch/xml_builders.hpp"

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ls {

struct DownloadControl {
    std::atomic<bool> paused{false};
    std::atomic<bool> cancelled{false};
};

struct DownloadResult {
    bool ok = false;
    bool paused = false;
    bool cancelled = false;
    std::string final_path;
    std::string sha256_hex;
    std::string error;
};

// Returns %ProgramData%\LangSwitch\Cache (creates directories if missing).
std::string get_cache_root_dir();

// WinHTTP GET/POST helper (UTF-8 body, TLS 1.2/1.3, respects system proxy).
bool winhttp_request(const std::string& method,
                     const std::string& url,
                     const std::string& body,
                     const std::vector<std::pair<std::string, std::string>>& headers,
                     std::string& response_body,
                     uint32_t& status_code,
                     std::string& error_out);

// Inline resumable WinHTTP file downloader (.part + HTTP Range resume + optional URL refresh callback
// if an FE3 P1 signed URL expired while paused).
DownloadResult download_file_inline(
    const std::string& tag,
    const std::string& url,
    const std::string& dest_path,
    DownloadControl& ctrl,
    const ProgressCallback& on_progress,
    const std::function<std::string()>& refresh_url_fn = {});

// Computes SHA-256 hex digest using Windows BCrypt (CNG).
bool compute_file_sha256_hex(const std::string& file_path, std::string& hex_out, std::string& error_out);

// Verifies Authenticode signature via WinVerifyTrust (WINTRUST_ACTION_GENERIC_VERIFY_V2).
bool verify_file_authenticode(const std::string& file_path, std::string& error_out);

// Resolves Store Product ID or deterministic PackageFamilyName -> WuCategoryId via DisplayCatalog.
std::optional<std::string> resolve_store_wu_category_id(const std::string& product_id,
                                                        const std::string& package_family_name,
                                                        std::string& error_out);

// Full 3-step FE3 SOAP 1.2 resolution (GetCookie -> SyncUpdates -> GetExtendedUpdateInfo2)
// returning direct pre-signed Microsoft CDN download URLs for Store-free LXP .appx/.msix packages.
bool resolve_fe3_lxp_downloads(const LanguageCatalogItem& lang,
                               const OsInfo& os,
                               std::vector<Fe3DownloadFile>& files_out,
                               const LogCallback& on_log,
                               std::string& error_out);

// Downloads & verifies all LXP packages for `lang` into the local cache inline.
bool download_lxp_inline(const LanguageCatalogItem& lang,
                         const OsInfo& os,
                         DownloadControl& ctrl,
                         std::vector<std::string>& cached_files_out,
                         const ProgressCallback& on_progress,
                         const LogCallback& on_log,
                         std::string& error_out);

// Downloads & verifies CBS Language Pack (.cab/.esd) inline for Windows 8/8.1 (pinned WU catalog)
// or Windows 10/11 (WU FE3 SOAP + wimgapi.dll ESD extraction when needed).
bool download_cbs_lp_inline(const LanguageCatalogItem& lang,
                            const OsInfo& os,
                            DownloadControl& ctrl,
                            std::string& cached_path_out,
                            const ProgressCallback& on_progress,
                            const LogCallback& on_log,
                            std::string& error_out);

// Extracts an .esd (compressed WIM) image to dest_dir using dynamically loaded wimgapi.dll.
bool extract_esd_via_wimgapi(const std::string& esd_path,
                             const std::string& dest_dir,
                             std::string& error_out);

} // namespace ls
