#pragma once

#include "langswitch/types.hpp"

#include <string>

namespace ls {

// Performs a fast, read-only OS audit (works unelevated on Win 8, 8.1, 10, 11).
// Uses RtlGetVersion, IsWow64Process2, SLGetWindowsInformationDWORD("Kernel-MUI-Number-Allowed"),
// GetUserPreferredUILanguages, GetSystemDefaultUILanguage, and registry checks.
OsInfo detect_os_info();

// Relaunches the current process with UAC elevation ("runas").
bool relaunch_elevated(const std::wstring& extra_args = L"");

// Utility UTF-8 <-> UTF-16 conversions for Win32 APIs.
std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& ws);

} // namespace ls
