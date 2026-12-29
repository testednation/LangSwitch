#pragma once

#include "langswitch/types.hpp"

#include <atomic>
#include <string>

namespace ls {

// Captures a pre-flight JSON snapshot of international registry keys and installed packs
// under %ProgramData%\LangSwitch\Snapshots\.
bool save_preflight_snapshot(const OsInfo& os,
                             const OfficeAudit& office,
                             std::string& snapshot_path_out,
                             std::string& error_out);

// Writes the urn:longhornGlobalizationUnattend XML and executes:
//   control.exe intl.cpl,,/f:"<temp.xml>"
// Also updates HKCU\Control Panel\International\User Profile\Languages on Win10/11.
bool apply_atomic_intl_sync(const SyncOptions& opts,
                            const OsInfo& os,
                            const LogCallback& on_log,
                            std::string& error_out);

// Runs the full power-safe Windows + Office language switch transaction:
// 1. Pre-flight + Snapshot
// 2. Install new CBS LP (if cached) + LXP + Basic/Fonts FODs
// 3. Atomic intl.cpl deep sync (User, Welcome Screen, New Users, System Locale)
// 4. Optional WinRE localization
// 5. Remove old LP ONLY after new LP succeeds (required for Single Language clean swap)
// 6. Optional Office C2R UI/Proofing sync
bool execute_full_language_switch(const SyncOptions& opts,
                                  const OsInfo& os,
                                  const OfficeAudit& office,
                                  std::atomic<bool>& cancel_flag,
                                  const ProgressCallback& on_progress,
                                  const LogCallback& on_log,
                                  std::string& error_out);

} // namespace ls
