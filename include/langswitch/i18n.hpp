#pragma once

#include <string>
#include <vector>

namespace ls::i18n {

// Sets active LangSwitch UI language (built-in: en-US, fr-CA/fr-FR, es-ES, de-DE, ja-JP, zh-CN;
// also auto-loads optional external UTF-8 .ini files from <exe_dir>\lang\<bcp47>.ini).
void set_ui_language(const std::string& bcp47, const std::string& exe_dir = {});
std::string get_ui_language();
std::vector<std::string> list_builtin_ui_languages();

// Translates a UI key to UTF-8 (falls back cleanly to English default).
std::string tr(const std::string& key);

// Parses UTF-8 key=value translation INI text (unit-testable on Linux & Windows).
size_t load_translations_from_ini_text(const std::string& ini_text);

} // namespace ls::i18n
