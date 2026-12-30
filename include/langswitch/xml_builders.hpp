#pragma once

#include "langswitch/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ls {

// --- FE3 (Microsoft Store / Windows Update SOAP 1.2) ---

struct Fe3UpdateRevision {
    std::string update_id;
    std::string revision_number;
    std::string package_moniker;
    std::string file_name;
    std::string sha256_b64;
    uint64_t size_bytes = 0;
};

struct Fe3DownloadFile {
    std::string url;
    std::string file_name;
    std::string digest_b64;
    uint64_t expires_unix = 0; // Parsed from P1= query param when present
};

std::string xml_escape(const std::string& s);

// Builds SOAP 1.2 envelopes for fe3cr.delivery.mp.microsoft.com
std::string build_fe3_get_cookie_soap(const std::string& created_iso,
                                      const std::string& expires_iso);

std::string build_fe3_sync_updates_soap(const std::string& encrypted_cookie,
                                        const std::string& wu_category_id,
                                        const std::string& created_iso,
                                        const std::string& expires_iso,
                                        uint32_t os_build,
                                        Arch arch);

std::string build_fe3_extended_info_soap(const std::string& encrypted_cookie,
                                         const std::vector<Fe3UpdateRevision>& revisions,
                                         const std::string& created_iso,
                                         const std::string& expires_iso);

// Builds DisplayCatalog lookup URL for deterministic LXP PackageFamilyName fallback
std::string build_displaycatalog_pfn_url(const std::string& package_family_name);

// Builds FE3 SOAP SyncUpdates request for Windows 10/11 CBS Language Pack (.esd/.cab)
std::string build_fe3_cbs_lp_sync_soap(const std::string& encrypted_cookie,
                                       const std::string& created_iso,
                                       const std::string& expires_iso,
                                       uint32_t os_build,
                                       Arch arch,
                                       const std::string& bcp47);

// Parses FE3 SOAP responses
std::optional<std::string> parse_fe3_cookie(const std::string& soap_xml);
std::vector<Fe3UpdateRevision> parse_fe3_sync_revisions(const std::string& soap_xml, Arch filter_arch);
std::vector<Fe3DownloadFile> parse_fe3_download_urls(const std::string& soap_xml);

// Parses Microsoft CDN P1=<unix_ts> expiry timestamp from a signed FE3 URL
uint64_t parse_cdn_url_expiry(const std::string& url);

// Parses 4-part package version (e.g. "_26100.42.155.0_") from an LXP filename
bool parse_package_version_quad(const std::string& filename, uint32_t out[4]);

// Selects the single best unencrypted installable LXP package matching os_build
// (avoids downloading all ~18 historical OS build versions returned by Microsoft FE3)
std::optional<Fe3DownloadFile> select_best_lxp_download(const std::vector<Fe3DownloadFile>& files,
                                                        uint32_t os_build);

// --- intl.cpl Atomic Globalization XML (Windows 8 / 8.1 / 10 / 11) ---
std::string build_intl_unattend_xml(const SyncOptions& opts, const std::string& keyboard_id);

// --- Office Click-to-Run VersionDescriptor & CLI Builders ---

struct OfficeDeltaFile {
    std::string relative_path; // e.g. "Office/Data/16.0.18324.20194/i641036.cab"
    std::string url;           // Full officecdn.microsoft.com URL
    std::string file_name;
    bool required = true;
};

// Parses VersionDescriptor.xml (extracted from v64.cab/v32.cab) to verify available version & build
std::optional<std::string> parse_office_version_descriptor(const std::string& xml);

// Computes exact Office CDN delta files needed for a language pack or proofing tools
std::vector<OfficeDeltaFile> build_office_language_delta_files(
    const OfficeC2RInfo& office,
    const std::string& culture,
    uint32_t lcid,
    bool proofing_only);

// Builds zero-ODT OfficeClickToRun.exe command line pointed at a verified local cache
std::string build_office_c2r_add_cmdline(
    const OfficeC2RInfo& office,
    const std::string& local_cache_root,
    const std::string& culture,
    bool proofing_only,
    bool force_app_shutdown);

std::string build_office_c2r_remove_cmdline(
    const std::string& product_id,
    const std::string& culture,
    bool force_app_shutdown);

} // namespace ls
