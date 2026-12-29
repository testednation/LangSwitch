#pragma once

#include "langswitch/types.hpp"
#include "langswitch/net_fe3.hpp"

#include <string>
#include <vector>

namespace ls {

// Audits installed Microsoft Office Click-to-Run (64-bit & 32-bit registry views)
// and legacy Office MSI installations (MsiEnumProductsW).
OfficeAudit detect_office_audit();

// Downloads v64_<ver>.cab (or v32), extracts VersionDescriptor.xml via cabinet.dll (FDICopy),
// then downloads all required language delta CAB/DAT files inline into the local cache.
bool download_office_language_inline(const OfficeC2RInfo& office,
                                     const LanguageCatalogItem& lang,
                                     bool proofing_only,
                                     DownloadControl& ctrl,
                                     std::string& cache_root_out,
                                     const ProgressCallback& on_progress,
                                     const LogCallback& on_log,
                                     std::string& error_out);

// Runs the machine's own OfficeClickToRun.exe against a verified local cache (zero ODT needed).
bool install_office_language_from_cache(const OfficeC2RInfo& office,
                                        const std::string& cache_root,
                                        const std::string& culture,
                                        bool proofing_only,
                                        bool force_app_shutdown,
                                        const LogCallback& on_log,
                                        std::string& error_out);

bool remove_office_language(const OfficeC2RInfo& office,
                            const std::string& culture,
                            bool force_app_shutdown,
                            const LogCallback& on_log,
                            std::string& error_out);

// Updates HKCU\Software\Microsoft\Office\16.0\Common\LanguageResources
bool set_office_language_preferences(const std::string& culture,
                                     bool follow_system_ui,
                                     std::string& error_out);

// Checks if WINWORD.EXE / EXCEL.EXE / POWERPNT.EXE / OUTLOOK.EXE are currently running.
std::vector<std::string> find_running_office_apps();

} // namespace ls
