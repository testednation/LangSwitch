#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ls {

enum class Arch : uint8_t {
    Unknown = 0,
    X86,
    X64,
    Arm64
};

inline std::string arch_to_string(Arch a) {
    switch (a) {
        case Arch::X86:   return "x86";
        case Arch::X64:   return "x64";
        case Arch::Arm64: return "arm64";
        default:          return "unknown";
    }
}

enum class OsFamily : uint8_t {
    Unknown = 0,
    Win8,        // 6.2.9200
    Win81,       // 6.3.9600
    Win10Pre1803,// 10.0.10240 - 16299 (CBS + FOD v1)
    Win10Modern, // 10.0.17134 - 19045 (CBS + LXP + FOD v2)
    Win11        // 10.0.22000+        (CBS + LXP + FOD v2)
};

struct OsInfo {
    uint32_t major = 0;
    uint32_t minor = 0;
    uint32_t build = 0;
    uint32_t ubr = 0;
    OsFamily family = OsFamily::Unknown;
    Arch arch = Arch::Unknown;
    std::string product_name;       // e.g. "Windows 11 Home Single Language"
    std::string edition_id;         // e.g. "CoreSingleLanguage"
    uint32_t mui_number_allowed = 0;// 0 = unlimited, 1 = Single Language / CountrySpecific
    bool single_language_lock = false;
    bool store_installed = false;
    bool is_elevated = false;
    std::string active_ui_lang;     // e.g. "en-US"
    std::string pending_ui_lang;    // e.g. "fr-CA" when PreferredUILanguagesPending is set
    std::string system_locale;      // e.g. "en-US"
    std::vector<std::string> installed_ui_langs;
};

struct OfficeC2RInfo {
    bool installed = false;
    std::string version;            // e.g. "16.0.18324.20194"
    std::string platform;           // "x64" or "x86"
    std::string cdn_base_url;       // e.g. "http://officecdn.microsoft.com/pr/492350f6-..."
    std::string channel_name;       // Human-friendly channel name
    std::string client_culture;     // e.g. "en-us"
    std::string click_to_run_exe;   // Full path to OfficeClickToRun.exe
    std::string executing_scenario; // Non-empty if C2R is currently busy
    bool follow_system_ui = true;
    std::vector<std::string> product_release_ids; // e.g. O365ProPlusRetail, VisioPro2021Volume
    std::vector<std::string> installed_cultures;
};

struct OfficeMsiProduct {
    std::string product_code;
    std::string display_name;
    std::string version;
};

struct OfficeAudit {
    OfficeC2RInfo c2r;
    std::vector<OfficeMsiProduct> legacy_msi;
};

enum class LangInstallState : uint8_t {
    AvailableOnline = 0,
    Downloading,
    Paused,
    CachedVerified,
    Installed,
    Active
};

struct LanguageCatalogItem {
    std::string bcp47;              // e.g. "fr-CA"
    std::string display_name;       // e.g. "French (Canada)"
    uint32_t lcid = 0;              // e.g. 3084 (0x0C0C)
    std::string keyboard_id;        // e.g. "0c0c:00001009"
    std::string lxp_product_id;     // Microsoft Store ProductId for LXP (Win10 1803+/11)
    std::string lxp_wu_category_id; // Optional known WuCategoryId GUID
    std::string office_culture;     // e.g. "fr-fr" or "fr-ca" (lowercase Office tag)
    uint32_t est_os_mb = 130;
    uint32_t est_office_full_mb = 380;
    uint32_t est_office_proof_mb = 32;
};

struct SyncOptions {
    std::string target_bcp47;
    std::string fallback_bcp47 = "en-US";
    bool copy_to_welcome_screen = true;
    bool copy_to_new_users = true;
    bool set_system_locale = true;
    bool add_keyboard = false;
    bool install_basic_fods = true;
    bool install_lxp = true;
    bool sync_office_ui = true;
    bool office_proofing_only = false;
    bool localize_winre = false;
    bool remove_old_language = false; // Forced true on Single Language after verifying new LP
};

struct ProgressEvent {
    std::string tag;                // e.g. "fr-CA" or "GLOBAL"
    std::string stage;              // "FE3", "HTTP", "VERIFY", "DISM", "INTL", "OFFICE"
    std::string message;
    uint64_t bytes_done = 0;
    uint64_t bytes_total = 0;
    int percent = 0;                // 0..100
    double speed_mbps = 0.0;
    bool done = false;
    bool failed = false;
};

using LogCallback = std::function<void(const std::string& tag, const std::string& msg)>;
using ProgressCallback = std::function<void(const ProgressEvent& ev)>;

} // namespace ls
