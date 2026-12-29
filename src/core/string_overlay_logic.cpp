#include "langswitch/string_overlay.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace ls {

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trim_copy(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string unescape_ini_val(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char next = s[i + 1];
            if (next == 'n') { out.push_back('\n'); ++i; continue; }
            if (next == 'r') { out.push_back('\r'); ++i; continue; }
            if (next == 't') { out.push_back('\t'); ++i; continue; }
            if (next == '\\') { out.push_back('\\'); ++i; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string escape_ini_val(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

} // namespace

std::string normalize_overlay_module_name(const std::string& path_or_name) {
    size_t slash = path_or_name.find_last_of("\\/");
    std::string base = (slash == std::string::npos) ? path_or_name : path_or_name.substr(slash + 1);
    base = to_lower_ascii(trim_copy(base));
    if (base.size() > 4 && base.substr(base.size() - 4) == ".mui") {
        base.resize(base.size() - 4);
    }
    return base;
}

StringOverlayTable parse_string_overlay_ini(const std::string& ini_text) {
    StringOverlayTable tbl;
    std::string text = ini_text;
    // Strip UTF-8 BOM if present
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }

    std::istringstream is(text);
    std::string line;
    std::string section;

    while (std::getline(is, line)) {
        std::string t = trim_copy(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;

        if (t.front() == '[' && t.back() == ']') {
            section = to_lower_ascii(trim_copy(t.substr(1, t.size() - 2)));
            continue;
        }

        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_copy(t.substr(0, eq));
        std::string val = unescape_ini_val(t.substr(eq + 1));
        if (!val.empty() && val.back() == '\r') val.pop_back();

        if (section == "meta") {
            std::string lk = to_lower_ascii(key);
            if (lk == "lang") tbl.lang = trim_copy(val);
            else if (lk == "fallback") tbl.fallback = trim_copy(val);
        } else if (section == "global.text" || section == "global") {
            tbl.global_text[unescape_ini_val(key)] = val;
        } else if (section.size() > 8 && section.substr(section.size() - 8) == ".strings") {
            std::string mod = normalize_overlay_module_name(section.substr(0, section.size() - 8));
            try {
                uint32_t id = static_cast<uint32_t>(std::stoul(key));
                tbl.module_strings[mod][id] = val;
            } catch (...) {}
        } else if (section.size() > 5 && section.substr(section.size() - 5) == ".text") {
            std::string mod = normalize_overlay_module_name(section.substr(0, section.size() - 5));
            tbl.module_text[mod][unescape_ini_val(key)] = val;
        }
    }
    return tbl;
}

std::string serialize_string_overlay_ini(const StringOverlayTable& table) {
    std::ostringstream os;
    os << "; LangSwitch Tier-3 String Overlay (.ini)\n"
       << "[meta]\n"
       << "lang=" << table.lang << "\n"
       << "fallback=" << table.fallback << "\n\n";

    for (const auto& [mod, entries] : table.module_strings) {
        if (entries.empty()) continue;
        os << "[" << mod << ".strings]\n";
        for (const auto& [id, text] : entries) {
            os << id << "=" << escape_ini_val(text) << "\n";
        }
        os << "\n";
    }

    for (const auto& [mod, entries] : table.module_text) {
        if (entries.empty()) continue;
        os << "[" << mod << ".text]\n";
        for (const auto& [orig, trans] : entries) {
            os << escape_ini_val(orig) << "=" << escape_ini_val(trans) << "\n";
        }
        os << "\n";
    }

    if (!table.global_text.empty()) {
        os << "[global.text]\n";
        for (const auto& [orig, trans] : table.global_text) {
            os << escape_ini_val(orig) << "=" << escape_ini_val(trans) << "\n";
        }
    }
    return os.str();
}

std::optional<std::string> lookup_overlay_string_by_id(const StringOverlayTable& table,
                                                       const std::string& module_name,
                                                       uint32_t resource_id) {
    const std::string mod = normalize_overlay_module_name(module_name);
    auto mit = table.module_strings.find(mod);
    if (mit == table.module_strings.end()) return std::nullopt;
    auto sit = mit->second.find(resource_id);
    if (sit == mit->second.end()) return std::nullopt;
    return sit->second;
}

std::optional<std::string> lookup_overlay_text(const StringOverlayTable& table,
                                               const std::string& module_name,
                                               const std::string& original_utf8) {
    if (original_utf8.empty()) return std::nullopt;
    const std::string mod = normalize_overlay_module_name(module_name);
    auto mit = table.module_text.find(mod);
    if (mit != table.module_text.end()) {
        auto it = mit->second.find(original_utf8);
        if (it != mit->second.end()) return it->second;
    }
    auto git = table.global_text.find(original_utf8);
    if (git != table.global_text.end()) return git->second;
    return std::nullopt;
}

std::u16string utf8_to_u16(const std::string& utf8) {
    std::u16string out;
    out.reserve(utf8.size());
    size_t i = 0;
    const size_t n = utf8.size();
    while (i < n) {
        uint32_t cp = 0;
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < n) {
            cp = ((c & 0x0F) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < n) {
            cp = ((c & 0x07) << 18) |
                 ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 2]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(utf8[i + 3]) & 0x3F);
            i += 4;
        } else {
            cp = 0xFFFD;
            i += 1;
        }

        if (cp <= 0xFFFF) {
            out.push_back(static_cast<char16_t>(cp));
        } else {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

std::string u16_to_utf8(const std::u16string& u16) {
    std::string out;
    out.reserve(u16.size());
    size_t i = 0;
    const size_t n = u16.size();
    while (i < n) {
        uint32_t cp = u16[i++];
        if (cp >= 0xD800 && cp <= 0xDBFF && i < n) {
            uint32_t lo = u16[i];
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                ++i;
            }
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

bool decode_rt_string_block(const std::vector<uint8_t>& raw, std::array<std::u16string, 16>& out) {
    size_t pos = 0;
    for (size_t idx = 0; idx < 16; ++idx) {
        if (pos + 2 > raw.size()) return false;
        uint16_t len = static_cast<uint16_t>(raw[pos]) | (static_cast<uint16_t>(raw[pos + 1]) << 8);
        pos += 2;
        if (pos + static_cast<size_t>(len) * 2 > raw.size()) return false;
        out[idx].clear();
        out[idx].reserve(len);
        for (uint16_t k = 0; k < len; ++k) {
            uint16_t ch = static_cast<uint16_t>(raw[pos]) | (static_cast<uint16_t>(raw[pos + 1]) << 8);
            pos += 2;
            out[idx].push_back(static_cast<char16_t>(ch));
        }
    }
    return true;
}

std::vector<uint8_t> encode_rt_string_block(const std::array<std::u16string, 16>& entries) {
    std::vector<uint8_t> raw;
    for (const auto& s : entries) {
        uint16_t len = static_cast<uint16_t>(std::min<size_t>(s.size(), 65535));
        raw.push_back(static_cast<uint8_t>(len & 0xFF));
        raw.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        for (uint16_t k = 0; k < len; ++k) {
            uint16_t ch = static_cast<uint16_t>(s[k]);
            raw.push_back(static_cast<uint8_t>(ch & 0xFF));
            raw.push_back(static_cast<uint8_t>((ch >> 8) & 0xFF));
        }
    }
    return raw;
}

} // namespace ls
