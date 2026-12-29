#pragma once

#include "langswitch/types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace ls {

// Built-in catalog of Windows 8-11 & Office languages with LCIDs, keyboard layouts,
// and official Microsoft Store LXP Product IDs.
const std::vector<LanguageCatalogItem>& get_language_catalog();

std::optional<LanguageCatalogItem> find_language_by_tag(const std::string& bcp47);

// Maps an Office Click-to-Run channel GUID (from CDNBaseUrl) to a readable name.
std::string office_channel_name_from_cdn_url(const std::string& cdn_url);

// Deterministic Microsoft Store Package Family Name for any Windows 10/11 LXP:
// e.g. "fr-CA" -> "Microsoft.LanguageExperiencePackfr-CA_8wekyb3d8bbwe"
std::string build_lxp_package_family_name(const std::string& bcp47);

// Official Microsoft download.windowsupdate.com CBS lp.cab lookup for frozen Win 8 / 8.1 builds (x86 & x64).
std::optional<std::string> find_win8_cbs_lp_url(OsFamily family, Arch arch, const std::string& bcp47);

} // namespace ls
