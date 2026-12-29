#include "langswitch/i18n.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace ls::i18n {

namespace {

std::string g_active_lang = "en-US";
std::unordered_map<std::string, std::string> g_strings;

std::string to_lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

const std::unordered_map<std::string, std::string>& default_english() {
    static const std::unordered_map<std::string, std::string> kEn = {
        {"app.title",          "LangSwitch — Windows 8-11 & Office Language Manager"},
        {"tab.windows",        "Windows Languages"},
        {"tab.office",         "Office (UI & Proofing)"},
        {"tab.offline",        "Offline & System Replace"},
        {"tab.power",          "Power Tools & Profiles"},
        {"tab.logs",           "Health & Live Logs"},
        {"btn.download",       "Download Inline"},
        {"btn.pause",          "Pause / Resume"},
        {"btn.cancel",         "Cancel"},
        {"btn.apply",          "Apply & Sync Selected"},
        {"btn.elevate",        "Elevate (UAC)"},
        {"btn.admin",          "Administrator"},
        {"btn.off_full",       "+ Download Full UI Pack"},
        {"btn.off_proof",      "+ Download Proofing Only"},
        {"btn.off_repair",     "Fix Broken Spellcheck"},
        {"btn.off_remove",     "Remove Language"},
        {"btn.sys_ifeo",       "Replace lpksetup (IFEO Hook - Safe)"},
        {"btn.sys_direct",     "Replace System32\\lpksetup.exe Directly"},
        {"btn.sys_restore",    "Restore Original System Files"},
        {"btn.sync_uwp",       "Sync Inbox UWP Apps"},
        {"btn.boot_winre",     "Localize BootMgr & WinRE"},
        {"btn.lcu_repair",     "Repair Post-LCU Mixed Strings"},
        {"btn.reclaim",        "Audit & Reclaim Orphan Space"},
        {"btn.shell_reg",      "Register .cab/.mlc/.langkit Menu"},
        {"btn.save_profile",   "Save Split-Language Profile"},
        {"btn.offline_wim",    "Pre-Localize Offline WIM / Drive"},
        {"status.ready",       "Ready — select a language to download inline or apply."}
    };
    return kEn;
}

void load_builtin_locale(const std::string& bcp47) {
    g_strings = default_english();
    const std::string l = to_lower_copy(bcp47);

    if (l.rfind("fr", 0) == 0) {
        g_strings["tab.windows"]      = "Langues Windows";
        g_strings["tab.office"]       = "Office (UI et Vérification)";
        g_strings["tab.offline"]      = "Hors ligne et Système";
        g_strings["tab.power"]        = "Outils avancés et Profils";
        g_strings["tab.logs"]         = "Santé et Journaux";
        g_strings["btn.download"]     = "Télécharger ici";
        g_strings["btn.pause"]        = "Pause / Reprendre";
        g_strings["btn.cancel"]       = "Annuler";
        g_strings["btn.apply"]        = "Appliquer et Synchroniser";
        g_strings["btn.off_repair"]   = "Réparer le correcteur";
        g_strings["btn.sys_restore"]  = "Restaurer les fichiers Windows";
        g_strings["status.ready"]     = "Prêt — sélectionnez une langue à télécharger ou appliquer.";
    } else if (l.rfind("es", 0) == 0) {
        g_strings["tab.windows"]      = "Idiomas de Windows";
        g_strings["tab.office"]       = "Office (UI y Corrección)";
        g_strings["tab.offline"]      = "Sin conexión y Sistema";
        g_strings["tab.power"]        = "Herramientas y Perfiles";
        g_strings["tab.logs"]         = "Salud y Registros";
        g_strings["btn.download"]     = "Descargar en línea";
        g_strings["btn.pause"]        = "Pausar / Reanudar";
        g_strings["btn.cancel"]       = "Cancelar";
        g_strings["btn.apply"]        = "Aplicar y Sincronizar";
        g_strings["btn.off_repair"]   = "Reparar corrector ortográfico";
        g_strings["btn.sys_restore"]  = "Restaurar archivos originales";
        g_strings["status.ready"]     = "Listo — selecciona un idioma para descargar o aplicar.";
    } else if (l.rfind("de", 0) == 0) {
        g_strings["tab.windows"]      = "Windows-Sprachen";
        g_strings["tab.office"]       = "Office (UI & Korrektur)";
        g_strings["tab.offline"]      = "Offline & Systemdateien";
        g_strings["tab.power"]        = "Profi-Tools & Profile";
        g_strings["tab.logs"]         = "Status & Protokolle";
        g_strings["btn.download"]     = "Direkt herunterladen";
        g_strings["btn.pause"]        = "Pause / Fortsetzen";
        g_strings["btn.cancel"]       = "Abbrechen";
        g_strings["btn.apply"]        = "Anwenden & Synchronisieren";
        g_strings["btn.off_repair"]   = "Rechtschreibung reparieren";
        g_strings["btn.sys_restore"]  = "Originaldateien wiederherstellen";
        g_strings["status.ready"]     = "Bereit — Sprache zum Herunterladen oder Anwenden wählen.";
    } else if (l.rfind("ja", 0) == 0) {
        g_strings["tab.windows"]      = "Windows 言語";
        g_strings["tab.office"]       = "Office (UI・校正ツール)";
        g_strings["tab.offline"]      = "オフライン・システム置換";
        g_strings["tab.power"]        = "拡張ツール・プロファイル";
        g_strings["tab.logs"]         = "診断・ログ";
        g_strings["btn.download"]     = "アプリ内ダウンロード";
        g_strings["btn.pause"]        = "一時停止 / 再開";
        g_strings["btn.cancel"]       = "キャンセル";
        g_strings["btn.apply"]        = "適用して同期";
        g_strings["status.ready"]     = "準備完了 — 言語を選択してください。";
    } else if (l.rfind("zh", 0) == 0) {
        g_strings["tab.windows"]      = "Windows 语言";
        g_strings["tab.office"]       = "Office (界面与校对)";
        g_strings["tab.offline"]      = "离线与系统替换";
        g_strings["tab.power"]        = "高级工具与配置文件";
        g_strings["tab.logs"]         = "健康与实时日志";
        g_strings["btn.download"]     = "应用内下载";
        g_strings["btn.pause"]        = "暂停 / 继续";
        g_strings["btn.cancel"]       = "取消";
        g_strings["btn.apply"]        = "应用并同步";
        g_strings["status.ready"]     = "就绪 — 请选择要在线下载或应用的语言。";
    }
}

} // namespace

size_t load_translations_from_ini_text(const std::string& ini_text) {
    if (g_strings.empty()) g_strings = default_english();
    std::istringstream iss(ini_text);
    std::string line;
    size_t count = 0;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (!k.empty()) {
            g_strings[k] = v;
            ++count;
        }
    }
    return count;
}

void set_ui_language(const std::string& bcp47, const std::string& exe_dir) {
    g_active_lang = bcp47.empty() ? "en-US" : bcp47;
    load_builtin_locale(g_active_lang);

    if (!exe_dir.empty()) {
        std::filesystem::path ini = std::filesystem::path(exe_dir) / "lang" / (g_active_lang + ".ini");
        std::error_code ec;
        if (std::filesystem::exists(ini, ec)) {
            std::ifstream ifs(ini, std::ios::binary);
            std::ostringstream ss;
            ss << ifs.rdbuf();
            load_translations_from_ini_text(ss.str());
        }
    }
}

std::string get_ui_language() {
    return g_active_lang;
}

std::vector<std::string> list_builtin_ui_languages() {
    return {"en-US", "fr-CA", "es-ES", "de-DE", "ja-JP", "zh-CN"};
}

std::string tr(const std::string& key) {
    if (g_strings.empty()) g_strings = default_english();
    auto it = g_strings.find(key);
    if (it != g_strings.end()) return it->second;
    const auto& en = default_english();
    auto it2 = en.find(key);
    return (it2 != en.end()) ? it2->second : key;
}

} // namespace ls::i18n
