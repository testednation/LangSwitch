#pragma once

#include "langswitch/types.hpp"

#include <string>
#include <vector>

namespace ls {

enum class SystemReplaceMode : uint8_t {
    None = 0,
    IfeoHook,           // Safe & SFC-clean: HKLM\...\IFEO\lpksetup.exe Debugger -> LangSwitch.exe
    DirectFileReplace   // Advanced: Backup & replace System32\lpksetup.exe directly with LangSwitch.exe
};

struct SystemIntegrationStatus {
    bool ifeo_active = false;
    std::string ifeo_target;
    bool direct_replaced = false;
    bool overwritten_by_wu = false; // True if backup exists, IFEO is off, and System32\lpksetup.exe was reverted by Windows Update
    bool backup_exists = false;
    std::string backup_path;
    std::string backup_sha256;
    std::string system_lpksetup_path;
};

struct LpkSetupArgs {
    bool install = false;         // /i [lang1 lang2 ...]
    bool uninstall = false;       // /u [lang1 lang2 ...]
    bool silent = false;          // /s
    bool force = false;           // /f
    bool no_reboot = false;       // /r
    std::string cab_path;         // /p <path>
    std::vector<std::string> langs;
};

// Portable parser for Windows lpksetup.exe command-line switches (/i, /u, /p, /r, /s, /f).
LpkSetupArgs parse_lpksetup_args(const std::vector<std::string>& args);

// Inspects whether LangSwitch currently intercepts or replaces System32\lpksetup.exe.
SystemIntegrationStatus inspect_system_integration();

// Installs either IFEO interception (recommended, SFC-safe) or direct System32\lpksetup.exe
// replacement (takes ownership, saves verified SHA-256 backup under %ProgramData%\LangSwitch\Backups\).
bool install_lpksetup_replacement(SystemReplaceMode mode,
                                  const LogCallback& on_log,
                                  std::string& error_out);

// Cleanly removes IFEO hook and/or restores the original backed-up System32\lpksetup.exe.
bool restore_original_system_files(const LogCallback& on_log,
                                   std::string& error_out);

// Executes translated lpksetup.exe arguments using LangSwitch's DISM + atomic intl.cpl engine.
int run_lpksetup_compat_mode(const std::vector<std::string>& args);

} // namespace ls
