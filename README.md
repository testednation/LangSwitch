# LangSwitch

**LangSwitch** is a modern, pure C/C++ Win32 successor to Vistalizator built for **Windows 8, 8.1, 10, 11** (including Single Language, Country-Specific, and Store-less LTSC editions) and **Microsoft Office** (Click-to-Run 2016–2024 / LTSC / Microsoft 365 + legacy MSI detection).

![LangSwitch Windows Languages GUI](docs/screenshots/tab0_windows.png)

<details>
<summary>More real Windows GUI screenshots (Offline / System Replace & Power Tools / Profiles)</summary>

![Offline & System File Replacement](docs/screenshots/tab2_offline_sys.png)
![Power Tools & Split-Language Profiles](docs/screenshots/tab3_power_tools.png)

</details>

## Key Features
- **Pure Native C/C++20 + Win32 GUI:** Zero .NET, zero Electron, zero WebView2. Multi-resolution native app icon, adaptive Win10/11 Dark Mode, Win11 Mica backdrop, Per-Monitor DPI v2, live multi-language UI switcher (plus external `.ini` community translations), and graceful fallback on Windows 8/8.1 & WinPE.
- **44-Language Catalog & Inline In-App Downloads:** Direct resumable `WinHTTP` downloads (`Range:` pause/resume) with `BCrypt` SHA-256 + `WinVerifyTrust` Authenticode verification and custom-drawn `NM_CUSTOMDRAW` progress bars inside `SysListView32`.
- **Store-Free Windows LXP, CBS & Inbox UWP Resolution:** Built-in 3-step Microsoft FE3 SOAP 1.2 client (`GetCookie` -> `SyncUpdates` -> `GetExtendedUpdateInfo2`) with deterministic `Microsoft.LanguageExperiencePack<bcp47>_8wekyb3d8bbwe` PFN fallback, Windows 8/8.1 official `lp.cab` catalog (x86 & x64), Store-free Inbox UWP split language pack sync (Notepad, Paint, Calc, Photos, Snipping Tool, Terminal), and dynamic `wimgapi.dll` `.esd` extraction.
- **Power-Safe Single Language Clean Swap & Full-Stack Sync:** Detects `Kernel-MUI-Number-Allowed` via `slc.dll`, installs & verifies the target pack + atomic `intl.cpl` sync (Display Language, Welcome Screen, New Users, System Locale) + BootMgr/WinRE localization + Post-LCU mixed-string repair before removing old packs.
- **System File Replacement (`lpksetup.exe`):** Optional integration that lets LangSwitch replace Windows' built-in `lpksetup.exe` wizard—either via **SFC-clean IFEO interception** (recommended) or **direct `System32\lpksetup.exe` replacement** with automatic SHA-256 backup under `%ProgramData%\LangSwitch\Backups\` and 1-click restore. Includes an `lpksetup.exe` CLI compatibility shim (`/i`, `/u`, `/p`, `/r`, `/s`, `/f`).
- **Zero-ODT Office Click-to-Run & Legacy MSI Engine:** Downloads exact language delta CAB/DAT files inline from `officecdn.microsoft.com`, verifies `VersionDescriptor.xml` in-process via `cabinet.dll` (`FDICopy`), drives `OfficeClickToRun.exe` for **Full UI Packs** and **Proofing-Only Tools**, includes 1-click **Fix Broken Spellcheck**, and supports legacy Office 2016 MSI Proofing installers.
- **Power Tools, Offline WIM Pre-Localizer, Per-App Locale & Verified `.langkit` Bundles:** Native Win32 file/folder pickers for exporting/importing SHA-256 verified portable `.langkit` USB bundles, servicing offline `install.wim`/`install.esd` images or secondary Windows drives, launching legacy `.exe` apps with per-app language/codepage overrides (`CP 932/936/949/950/1251/1252`), managing saved Split-Language Profiles, reclaiming orphan language storage, and registering `.cab`/`.mlc`/`.langkit` shell context menus.
- **Universal Architecture Support (`x64`, `x86`, `ARM64` + `LangSwitch.exe` Stub):** Ships zero-dependency statically linked `LangSwitch-x64.exe`, `LangSwitch-x86.exe`, `LangSwitch-arm64.exe`, plus a lightweight universal `LangSwitch.exe` launcher stub that auto-dispatches to the native host architecture.
- **Dual GUI / CLI Entry Point:** Run `LangSwitch.exe` for GUI, or pass `--audit | --download <bcp47> | --apply <bcp47> | --sync-uwp <bcp47> | --offline-wim <path> <bcp47> | --launch-app <exe> <bcp47> [cp] | --export-kit <dir> | --import-kit <dir> | --replace-lpksetup [--direct] | --restore-system-files`.

## Building

### Windows (MSVC / Visual Studio 2022+)
```powershell
# 64-bit (x64)
cmake -B build-x64 -A x64
cmake --build build-x64 --config Release

# 32-bit (x86) + Universal LangSwitch.exe stub
cmake -B build-x86 -A Win32
cmake --build build-x86 --config Release

# ARM64
cmake -B build-arm64 -A ARM64
cmake --build build-arm64 --config Release
```

### Cross-Compiling Windows x64 & x86 on Linux (MinGW-w64)
```bash
# 64-bit -> build-win64/LangSwitch-x64.exe
cmake -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win64

# 32-bit -> build-win32/LangSwitch-x86.exe & build-win32/LangSwitch.exe
cmake -B build-win32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win32
```

### Host Unit Tests (Linux or Windows)
```bash
cmake -B build-tests -G Ninja
cmake --build build-tests --target langswitch_tests
ctest --test-dir build-tests --output-on-failure
```
