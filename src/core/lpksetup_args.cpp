#include "langswitch/sys_replace.hpp"

#include <algorithm>
#include <cctype>

namespace ls {

namespace {

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool looks_like_lpksetup_exe(const std::string& arg) {
    std::string lower = to_lower_ascii(arg);
    return lower.find("lpksetup.exe") != std::string::npos || lower == "lpksetup";
}

} // namespace

LpkSetupArgs parse_lpksetup_args(const std::vector<std::string>& raw_args) {
    LpkSetupArgs out;
    size_t i = 0;

    // When invoked via IFEO Debugger, Windows inserts the original lpksetup.exe path first
    if (i < raw_args.size() && looks_like_lpksetup_exe(raw_args[i])) {
        ++i;
    }

    for (; i < raw_args.size(); ++i) {
        const std::string& a = raw_args[i];
        const std::string lower = to_lower_ascii(a);

        if (lower == "/i" || lower == "-i") {
            out.install = true;
            // Optional language tags follow until next switch (starts with / or -)
            while (i + 1 < raw_args.size() && !raw_args[i + 1].empty() &&
                   raw_args[i + 1][0] != '/' && raw_args[i + 1][0] != '-') {
                out.langs.push_back(raw_args[++i]);
            }
        } else if (lower == "/u" || lower == "-u") {
            out.uninstall = true;
            while (i + 1 < raw_args.size() && !raw_args[i + 1].empty() &&
                   raw_args[i + 1][0] != '/' && raw_args[i + 1][0] != '-') {
                out.langs.push_back(raw_args[++i]);
            }
        } else if (lower == "/p" || lower == "-p") {
            if (i + 1 < raw_args.size()) {
                out.cab_path = raw_args[++i];
            }
        } else if (lower == "/s" || lower == "-s") {
            out.silent = true;
        } else if (lower == "/f" || lower == "-f") {
            out.force = true;
        } else if (lower == "/r" || lower == "-r") {
            out.no_reboot = true;
        } else if (lower == "/l" || lower == "-l") {
            // Legacy /l <lang> syntax
            if (i + 1 < raw_args.size()) {
                out.langs.push_back(raw_args[++i]);
            }
        }
    }
    return out;
}

} // namespace ls
