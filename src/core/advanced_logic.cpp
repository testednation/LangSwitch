#include "langswitch/advanced_features.hpp"
#include "langswitch/xml_builders.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace ls {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    return out;
}

std::optional<std::string> extract_json_str(const std::string& json, const std::string& key) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return std::nullopt;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return std::nullopt;
    size_t q1 = json.find('"', pos);
    if (q1 == std::string::npos) return std::nullopt;
    std::string val;
    for (size_t i = q1 + 1; i < json.size(); ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            val.push_back(json[++i]);
        } else if (json[i] == '"') {
            return val;
        } else {
            val.push_back(json[i]);
        }
    }
    return std::nullopt;
}

} // namespace

const std::vector<std::pair<std::string, std::string>>& get_inbox_uwp_apps() {
    static const std::vector<std::pair<std::string, std::string>> kInboxApps = {
        {"Notepad",       "Microsoft.WindowsNotepad_8wekyb3d8bbwe"},
        {"Paint",         "Microsoft.Paint_8wekyb3d8bbwe"},
        {"Calculator",    "Microsoft.WindowsCalculator_8wekyb3d8bbwe"},
        {"Photos",        "Microsoft.Windows.Photos_8wekyb3d8bbwe"},
        {"Snipping Tool", "Microsoft.ScreenSketch_8wekyb3d8bbwe"},
        {"Terminal",      "Microsoft.WindowsTerminal_8wekyb3d8bbwe"}
    };
    return kInboxApps;
}

std::vector<Fe3DownloadFile> filter_uwp_language_split_files(
    const std::vector<Fe3DownloadFile>& files,
    const std::string& bcp47) {
    std::vector<Fe3DownloadFile> out;
    const std::string full_tag = to_lower(bcp47);
    std::string base_tag = full_tag;
    size_t dash = base_tag.find('-');
    if (dash != std::string::npos) base_tag = base_tag.substr(0, dash);

    for (const auto& f : files) {
        const std::string fn = to_lower(f.file_name);
        if (fn.find(".blockmap") != std::string::npos) continue;
        // Split language resource packs contain "language-<full>" or "language-<base>"
        const bool match_full = fn.find("language-" + full_tag) != std::string::npos;
        const bool match_base = fn.find("language-" + base_tag + "_") != std::string::npos ||
                                fn.find("language-" + base_tag + ".") != std::string::npos;
        if (match_full || match_base) {
            out.push_back(f);
        }
    }
    return out;
}

std::string build_offline_oobe_unattend_xml(const std::string& bcp47,
                                            const std::string& keyboard_id,
                                            Arch arch) {
    const std::string proc_arch = (arch == Arch::X86) ? "x86" : ((arch == Arch::Arm64) ? "arm64" : "amd64");
    const std::string input_loc = keyboard_id.empty() ? bcp47 : keyboard_id;
    std::ostringstream os;
    os << R"(<?xml version="1.0" encoding="utf-8"?>)" << "\n"
       << R"(<unattend xmlns="urn:schemas-microsoft-com:unattend">)" << "\n"
       << R"(  <settings pass="oobeSystem">)" << "\n"
       << R"(    <component name="Microsoft-Windows-International-Core" processorArchitecture=")"
       << proc_arch
       << R"(" publicKeyToken="31bf3856ad364e35" language="neutral" versionScope="nonSxS">)" << "\n"
       << "      <UILanguage>" << xml_escape(bcp47) << "</UILanguage>\n"
       << "      <UILanguageFallback>en-US</UILanguageFallback>\n"
       << "      <SystemLocale>" << xml_escape(bcp47) << "</SystemLocale>\n"
       << "      <UserLocale>" << xml_escape(bcp47) << "</UserLocale>\n"
       << "      <InputLocale>" << xml_escape(input_loc) << "</InputLocale>\n"
       << "    </component>\n"
       << "  </settings>\n"
       << "</unattend>\n";
    return os.str();
}

std::string serialize_language_profile(const LanguageProfile& p) {
    std::ostringstream os;
    os << "{\n"
       << "  \"name\": \"" << json_escape(p.name) << "\",\n"
       << "  \"win_bcp47\": \"" << json_escape(p.win_bcp47) << "\",\n"
       << "  \"system_locale\": \"" << json_escape(p.system_locale) << "\",\n"
       << "  \"office_ui\": \"" << json_escape(p.office_ui) << "\",\n"
       << "  \"keyboard_id\": \"" << json_escape(p.keyboard_id) << "\",\n"
       << "  \"office_follow_windows\": " << (p.office_follow_windows ? "true" : "false") << ",\n"
       << "  \"office_proofing\": [";
    for (size_t i = 0; i < p.office_proofing.size(); ++i) {
        if (i > 0) os << ", ";
        os << "\"" << json_escape(p.office_proofing[i]) << "\"";
    }
    os << "]\n}\n";
    return os.str();
}

std::optional<LanguageProfile> parse_language_profile(const std::string& json) {
    auto name = extract_json_str(json, "name");
    auto win = extract_json_str(json, "win_bcp47");
    if (!name || !win) return std::nullopt;

    LanguageProfile p;
    p.name = *name;
    p.win_bcp47 = *win;
    if (auto sl = extract_json_str(json, "system_locale")) p.system_locale = *sl;
    if (auto oui = extract_json_str(json, "office_ui")) p.office_ui = *oui;
    if (auto kb = extract_json_str(json, "keyboard_id")) p.keyboard_id = *kb;
    p.office_follow_windows = (json.find("\"office_follow_windows\": false") == std::string::npos);

    size_t arr = json.find("\"office_proofing\"");
    if (arr != std::string::npos) {
        size_t lb = json.find('[', arr);
        size_t rb = json.find(']', lb);
        if (lb != std::string::npos && rb != std::string::npos) {
            std::string inner = json.substr(lb + 1, rb - lb - 1);
            size_t pos = 0;
            while ((pos = inner.find('"', pos)) != std::string::npos) {
                size_t end = inner.find('"', pos + 1);
                if (end == std::string::npos) break;
                p.office_proofing.push_back(inner.substr(pos + 1, end - pos - 1));
                pos = end + 1;
            }
        }
    }
    return p;
}

std::string serialize_langkit_manifest(const std::string& os_build,
                                       const std::string& arch,
                                       const std::string& office_ver,
                                       const std::vector<LangkitFileEntry>& files) {
    std::ostringstream os;
    os << "{\n"
       << "  \"format\": \"langkit-v2\",\n"
       << "  \"os_build\": \"" << json_escape(os_build) << "\",\n"
       << "  \"arch\": \"" << json_escape(arch) << "\",\n"
       << "  \"office_version\": \"" << json_escape(office_ver) << "\",\n"
       << "  \"files\": [\n";
    for (size_t i = 0; i < files.size(); ++i) {
        os << "    {\"path\": \"" << json_escape(files[i].rel_path)
           << "\", \"sha256\": \"" << json_escape(files[i].sha256_hex) << "\"}"
           << (i + 1 < files.size() ? "," : "") << "\n";
    }
    os << "  ]\n}\n";
    return os.str();
}

std::vector<LangkitFileEntry> parse_langkit_manifest_files(const std::string& json) {
    std::vector<LangkitFileEntry> out;
    size_t pos = json.find("\"files\"");
    if (pos == std::string::npos) return out;
    while ((pos = json.find('{', pos)) != std::string::npos) {
        size_t end = json.find('}', pos);
        if (end == std::string::npos) break;
        std::string obj = json.substr(pos, end - pos + 1);
        auto rel = extract_json_str(obj, "path");
        auto sha = extract_json_str(obj, "sha256");
        if (rel && sha && !rel->empty() && !sha->empty()) {
            out.push_back({*rel, *sha});
        }
        pos = end + 1;
    }
    return out;
}

std::optional<std::string> find_legacy_office_msi_proofing_url(const std::string& culture, Arch arch) {
    // Official Microsoft Download Center direct links for Office 2016 MSI Proofing Tools
    const std::string c = to_lower(culture);
    const bool x64 = (arch != Arch::X86);
    if (c == "en-us") return x64 ? "https://download.microsoft.com/download/E/7/B/E7B8C52E-4E4F-4929-88B7-43B1B0F47E3A/proofingtools2016_en-us-x64.exe"
                                 : "https://download.microsoft.com/download/E/7/B/E7B8C52E-4E4F-4929-88B7-43B1B0F47E3A/proofingtools2016_en-us-x86.exe";
    if (c == "fr-fr") return x64 ? "https://download.microsoft.com/download/1/0/F/10F7B6C8-1D74-4F0F-9D38-2E7B7F1E7E2F/proofingtools2016_fr-fr-x64.exe"
                                 : "https://download.microsoft.com/download/1/0/F/10F7B6C8-1D74-4F0F-9D38-2E7B7F1E7E2F/proofingtools2016_fr-fr-x86.exe";
    if (c == "es-es") return x64 ? "https://download.microsoft.com/download/3/B/2/3B2C5298-4F8B-49A2-9418-29F060E0D06B/proofingtools2016_es-es-x64.exe"
                                 : "https://download.microsoft.com/download/3/B/2/3B2C5298-4F8B-49A2-9418-29F060E0D06B/proofingtools2016_es-es-x86.exe";
    if (c == "de-de") return x64 ? "https://download.microsoft.com/download/B/9/3/B93F2188-47C5-4A0C-A3E0-0F2C81E6A52A/proofingtools2016_de-de-x64.exe"
                                 : "https://download.microsoft.com/download/B/9/3/B93F2188-47C5-4A0C-A3E0-0F2C81E6A52A/proofingtools2016_de-de-x86.exe";
    return std::nullopt;
}

} // namespace ls
