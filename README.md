<p align="center">
  <img src="docs/icon.png" alt="LangSwitch Icon" width="120" height="120" />
</p>

<h1 align="center">LangSwitch</h1>

<p align="center">
  <strong>Modern, pure C/C++20 Win32 successor to Vistalizator for Windows 8–11 and Microsoft Office</strong><br />
  Zero .NET &bull; Zero Electron &bull; Zero WebView2 &bull; Statically linked x64, x86 &amp; ARM64 binaries
</p>

<p align="center">
  <a href="https://github.com/testednation/LangSwitch/actions/workflows/build.yml">
    <img src="https://github.com/testednation/LangSwitch/actions/workflows/build.yml/badge.svg" alt="Build &amp; Release CI" />
  </a>
  <a href="https://github.com/testednation/LangSwitch/releases/latest">
    <img src="https://img.shields.io/github/v/release/testednation/LangSwitch?label=Release" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/Windows-8%20%7C%208.1%20%7C%2010%20%7C%2011-0078D6?logo=windows" alt="Windows 8-11" />
  <img src="https://img.shields.io/badge/Arch-x64%20%7C%20x86%20%7C%20ARM64-2ea44f" alt="x64 x86 ARM64" />
</p>

---

**LangSwitch** manages display languages, proofing tools, offline packages, and emergency fallback string overlays across **Windows 8, 8.1, 10, 11** (including Single Language, Country-Specific, and Store-less LTSC editions) and **Microsoft Office** (Click-to-Run 2016–2024 / LTSC / Microsoft 365 + legacy MSI detection).

![LangSwitch Windows Languages GUI](docs/screenshots/tab0_windows.png)

<details>
<summary>More real Windows GUI screenshots (Offline / System Replace &amp; Power Tools / Tier-3 Fallback)</summary>

![Offline & System File Replacement](docs/screenshots/tab2_offline_sys.png)
![Power Tools, Profiles & Tier-3 Shim Fallback](docs/screenshots/tab3_power_tools.png)

</details>

## Key Features

- **Pure Native C/C++20 + Win32 GUI:** Zero external runtime DLLs. Multi-resolution native app icon (`docs/icon.png` / `res/LangSwitch.ico`), adaptive Win10/11 Dark Mode, Win11 Mica backdrop, Per-Monitor DPI v2, live multi-language UI switcher (plus external `.ini` community UI translations), and graceful fallback on Windows 8/8.1 & WinPE.
- **44-Language Catalog & Inline In-App Downloads:** Direct resumable `WinHTTP` downloads (`Range:` pause/resume) with `BCrypt` SHA-256 + `WinVerifyTrust` Authenticode verification and custom-drawn `NM_CUSTOMDRAW` progress bars inside `SysListView32`.
- **Store-Free Windows LXP, CBS & Inbox UWP Resolution:** Built-in 3-step Microsoft FE3 SOAP 1.2 client (`GetCookie` → `SyncUpdates` → `GetExtendedUpdateInfo2`) + DisplayCatalog lookup, deterministic `Microsoft.LanguageExperiencePack<bcp47>_8wekyb3d8bbwe` PFN fallback, Windows 8/8.1 official `lp.cab` catalog (x86 & x64), Store-free Inbox UWP split language pack sync (Notepad, Paint, Calc, Photos, Snipping Tool, Terminal), and dynamic `wimgapi.dll` `.esd` extraction.
- **Power-Safe Single Language Clean Swap & Full-Stack Sync:** Detects `Kernel-MUI-Number-Allowed` via `slc.dll`, installs & verifies the target pack + atomic `intl.cpl` sync (Display Language, Welcome Screen, New Users, System Locale) + BootMgr/WinRE localization + Post-LCU mixed-string repair before removing old packs.
- **System File Replacement (`lpksetup.exe`):** Optional integration that replaces Windows' built-in `lpksetup.exe` wizard—either via **SFC-clean IFEO interception** (recommended) or **direct `System32\lpksetup.exe` replacement** with automatic SHA-256 backup under `%ProgramData%\LangSwitch\Backups\` and 1-click restore. Includes an `lpksetup.exe` CLI compatibility shim (`/i`, `/u`, `/p`, `/r`, `/s`, `/f`).
- **Zero-ODT Office Click-to-Run & Legacy MSI Engine:** Downloads exact language delta CAB/DAT files inline from `officecdn.microsoft.com`, verifies `VersionDescriptor.xml` in-process via `cabinet.dll` (`FDICopy`), drives `OfficeClickToRun.exe` for **Full UI Packs** and **Proofing-Only Tools**, includes 1-click **Fix Broken Spellcheck**, and supports legacy Office 2016 MSI Proofing installers.
- **Tier-3 Fallback — Live IAT Shim + `.ini` String Overlays + Static `.mui` Compiler:** When official Microsoft language packs are unavailable, blocked by edition/policy, or fail to install, LangSwitch provides two zero-dependency fallback engines driven by plain UTF-8 `.ini` files:
  - **Static `.mui` Satellite Compiler (`--build-mui`):** Copies a base `.mui`/`.dll`/`.exe` resource binary and patches its `RT_STRING` 16-entry UTF-16LE blocks via `BeginUpdateResourceW`/`UpdateResourceW`/`EndUpdateResourceW`. Zero runtime hooks — compatible with Secure Boot, HVCI, and PPL.
  - **Live Per-App PE IAT Shim (`--shim-launch` & `--shim-capture`):** Architecture-neutral PE Import Address Table shim (`langswitch_shim-{x64,x86,arm64}.dll`) that intercepts `LoadStringW`, `SHLoadIndirectString`, `SetWindowTextW`, `CreateWindowExW`, `MessageBoxW`, and `AppendMenuW` across classic Win32 and Win10/11 API-set DLLs, or captures an app's live strings straight into a starter `.ini` template.
- **Power Tools, Offline WIM Pre-Localizer, Per-App Locale & Verified `.langkit` Bundles:** Native Win32 file/folder pickers for exporting/importing SHA-256 verified portable `.langkit` USB bundles, servicing offline `install.wim`/`install.esd` images or secondary Windows drives, launching legacy `.exe` apps with per-app language/codepage overrides (`CP 932/936/949/950/1251/1252`), managing saved Split-Language Profiles, reclaiming orphan language storage, and registering `.cab`/`.mlc`/`.langkit` shell context menus.
- **Universal Architecture Support (`x64`, `x86`, `ARM64` + `LangSwitch.exe` Stub):** Ships statically linked `LangSwitch-x64.exe`, `LangSwitch-x86.exe`, `LangSwitch-arm64.exe`, matching `langswitch_shim-{x64,x86,arm64}.dll`, sample `.ini` overlays, and a universal `LangSwitch.exe` launcher stub that auto-dispatches to the native host architecture.

## Tier-3 `.ini` String Overlay Format

Starter templates are included in [`overlays/fr-CA.sample.ini`](overlays/fr-CA.sample.ini) and [`overlays/es-ES.sample.ini`](overlays/es-ES.sample.ini):

```ini
[meta]
lang=fr-CA
fallback=en-US

[notepad.exe.strings]
# Exact Win32 RT_STRING resource IDs (works in both --build-mui and --shim-launch)
1=Sans titre
2=Bloc-notes

[notepad.exe.text]
# Per-module literal window/menu/dialog strings
&File=&Fichier
&Edit=&Edition

[global.text]
# Global fallback dictionary for common Win32 buttons & dialogs
OK=OK
Cancel=Annuler
Apply=Appliquer
```

## CLI Usage

Run `LangSwitch.exe` with no arguments for the native Win32 GUI, or invoke CLI subcommands directly (supports piped stdout/stderr and exit codes):

```powershell
LangSwitch.exe --audit                                        # OS, Office & system-file audit
LangSwitch.exe --download <bcp47>                             # Download Windows language pack inline
LangSwitch.exe --apply <bcp47>                                # Full-stack Windows + Office language switch
LangSwitch.exe --sync-uwp <bcp47>                             # Store-free Inbox UWP language pack sync
LangSwitch.exe --offline-wim <wim|drive> <bcp47> [lp.cab]     # Pre-localize offline WIM/ESD or drive
LangSwitch.exe --launch-app <exe> <bcp47> [codepage]          # Launch app with per-app locale/codepage
LangSwitch.exe --shim-launch <overlay.ini> <exe> [args...]    # Live IAT-shimmed string translation
LangSwitch.exe --shim-capture <out.ini> <exe> [args...]       # Capture app resource IDs & UI text to .ini
LangSwitch.exe --build-mui <src.mui> <overlay.ini> <out.mui>  # Compile static zero-hook .mui from .ini
LangSwitch.exe --export-kit <dir> / --import-kit <dir>        # Export/import SHA-256 verified .langkit
LangSwitch.exe --replace-lpksetup [--direct]                  # Replace lpksetup.exe (IFEO or direct)
LangSwitch.exe --restore-system-files                         # Restore original lpksetup.exe from backup
LangSwitch.exe --reclaim                                      # Reclaim orphan language pack caches
LangSwitch.exe --smoke-test [--smoke-test-net]                # Run self-check suite (GUI, crypto, .mui, shim)
```

## Building

### Windows (MSVC / Visual Studio 2022+)
```powershell
# 64-bit (x64) -> LangSwitch-x64.exe + langswitch_shim-x64.dll
cmake -B build-x64 -A x64
cmake --build build-x64 --config Release

# 32-bit (x86) -> LangSwitch-x86.exe + langswitch_shim-x86.dll + universal LangSwitch.exe stub
cmake -B build-x86 -A Win32
cmake --build build-x86 --config Release

# ARM64 -> LangSwitch-arm64.exe + langswitch_shim-arm64.dll
cmake -B build-arm64 -A ARM64
cmake --build build-arm64 --config Release
```

### Cross-Compiling Windows x64 & x86 on Linux (MinGW-w64)
```bash
# 64-bit -> build-win64/LangSwitch-x64.exe + langswitch_shim-x64.dll
cmake -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win64

# 32-bit -> build-win32/LangSwitch-x86.exe + langswitch_shim-x86.dll + LangSwitch.exe
cmake -B build-win32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win32
```

### Unit Tests & Windows Smoke Suite
```bash
# Portable host unit tests (Linux or Windows)
cmake -B build-tests -G Ninja
cmake --build build-tests --target langswitch_tests
ctest --test-dir build-tests --output-on-failure
```

```powershell
# Full Windows smoke test suite (x64, x86 WoW64, universal stub, Static .mui, Live IAT Shim & live FE3 probe)
pwsh -File scripts/smoke-test.ps1 -BinaryDir dist -IncludeNetwork
```
