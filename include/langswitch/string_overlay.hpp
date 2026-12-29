#pragma once

#include "langswitch/types.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ls {

struct StringOverlayTable {
    std::string lang;
    std::string fallback = "en-US";
    // module_lower (e.g. "notepad.exe", "shell32.dll") -> (resource_id -> utf8 translation)
    std::map<std::string, std::map<uint32_t, std::string>> module_strings;
    // module_lower -> (original_utf8 -> translated_utf8)
    std::map<std::string, std::map<std::string, std::string>> module_text;
    // global literal text dictionary (original_utf8 -> translated_utf8)
    std::map<std::string, std::string> global_text;
};

// --- Portable logic (unit-testable on Linux & Windows) ---

// Normalizes a module filename or path to lowercase basename without trailing ".mui"
// e.g. "C:\\Windows\\System32\\en-US\\notepad.exe.mui" -> "notepad.exe"
std::string normalize_overlay_module_name(const std::string& path_or_name);

// Parses / serializes UTF-8 .ini string overlay tables
StringOverlayTable parse_string_overlay_ini(const std::string& ini_text);
std::string serialize_string_overlay_ini(const StringOverlayTable& table);

// Lookup helpers (case-insensitive module matching)
std::optional<std::string> lookup_overlay_string_by_id(const StringOverlayTable& table,
                                                       const std::string& module_name,
                                                       uint32_t resource_id);
std::optional<std::string> lookup_overlay_text(const StringOverlayTable& table,
                                               const std::string& module_name,
                                               const std::string& original_utf8);

// Portable UTF-8 <-> UTF-16 helpers & Win32 RT_STRING 16-entry resource block codec
std::u16string utf8_to_u16(const std::string& utf8);
std::string u16_to_utf8(const std::u16string& u16);
bool decode_rt_string_block(const std::vector<uint8_t>& raw, std::array<std::u16string, 16>& out);
std::vector<uint8_t> encode_rt_string_block(const std::array<std::u16string, 16>& entries);

// --- Windows-native Tier-3 Fallback operations ---

struct MuiCompileStats {
    uint32_t blocks_scanned = 0;
    uint32_t strings_replaced = 0;
};

// Static .mui Satellite Compiler (zero runtime hooks; works under Secure Boot / HVCI / PPL):
// Copies src_mui_path -> out_mui_path and patches RT_STRING blocks using overlay_ini_path.
bool compile_mui_from_ini(const std::string& src_mui_path,
                          const std::string& overlay_ini_path,
                          const std::string& out_mui_path,
                          MuiCompileStats& stats_out,
                          const LogCallback& on_log,
                          std::string& error_out);

// Live Per-App Shim Launcher (CREATE_SUSPENDED + architecture-matched langswitch_shim-*.dll injection):
// If capture_mode == false: injects overlay_ini_path to live-translate LoadStringW, SHLoadIndirectString,
// SetWindowTextW, CreateWindowExW, MessageBoxW, AppendMenuW, InsertMenuItemW.
// If capture_mode == true: records loaded resource IDs & UI literals into overlay_ini_path on exit.
bool launch_app_with_shim(const std::string& exe_path,
                          const std::string& args,
                          const std::string& overlay_ini_path,
                          bool capture_mode,
                          bool wait_for_exit,
                          const LogCallback& on_log,
                          std::string& error_out);

} // namespace ls
