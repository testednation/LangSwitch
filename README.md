# LangSwitch

**LangSwitch** is a modern, pure C/C++ Win32 successor to Vistalizator built for **Windows 8, 8.1, 10, 11** (including Single Language, Country-Specific, and Store-less LTSC editions) and **Microsoft Office** (Click-to-Run 2016–2024 / LTSC / Microsoft 365 + legacy MSI detection).

## Key Features
- **Pure Native C/C++20 + Win32 GUI:** Zero .NET, zero Electron, zero WebView2. Adaptive Win10/11 Dark Mode, Win11 Mica backdrop, Per-Monitor DPI v2, and graceful fallback on Windows 8/8.1 & WinPE.
- **Inline In-App Downloads:** Direct resumable `WinHTTP` downloads (`Range:` pause/resume) with `BCrypt` SHA-256 + `WinVerifyTrust` Authenticode verification and custom-drawn `NM_CUSTOMDRAW` progress bars inside `SysListView32`.
- **Store-Free Windows LXP & CBS Resolution:** Built-in 3-step Microsoft FE3 SOAP 1.2 client (`GetCookie` -> `SyncUpdates` -> `GetExtendedUpdateInfo2`) with deterministic `Microsoft.LanguageExperiencePack<bcp47>_8wekyb3d8bbwe` PFN fallback, Windows 8/8.1 official `lp.cab` catalog (x86 & x64), and dynamic `wimgapi.dll` `.esd` extraction.
- **Power-Safe Single Language Clean Swap:** Detects `Kernel-MUI-Number-Allowed` via `slc.dll`, installs & verifies the target language pack + atomic `intl.cpl` sync first, and only then removes the previous language pack.
- **Full-Stack Sync (No Half-Translated OS):** Uses Windows' native `control.exe intl.cpl,,/f:<xml>` engine + Win10/11 User Profile language sync to align Display Language, Welcome Screen, New Users, and System Locale in one pass.
- **System File Replacement (`lpksetup.exe`):** Optional integration that lets LangSwitch replace Windows' built-in `lpksetup.exe` wizard—either via **SFC-clean IFEO interception** (recommended) or **direct `System32\lpksetup.exe` replacement** with automatic SHA-256 backup under `%ProgramData%\LangSwitch\Backups\` and 1-click restore. Includes an `lpksetup.exe` CLI compatibility shim (`/i`, `/u`, `/p`, `/r`, `/s`, `/f`).
- **Zero-ODT Office Click-to-Run Engine:** Downloads exact language delta CAB/DAT files inline from `officecdn.microsoft.com`, verifies `VersionDescriptor.xml` in-process via `cabinet.dll` (`FDICopy`), and drives the PC's own `OfficeClickToRun.exe` for both **Full UI Packs** and lightweight **Proofing-Only Tools**.
- **64-bit (`x64`) & 32-bit (`x86`) Native Builds:** Ships zero-dependency `LangSwitch-x64.exe` and `LangSwitch-x86.exe` (both statically linked with zero external runtime DLLs).
- **Dual GUI / CLI Entry Point:** Run `LangSwitch-x64.exe` (or `-x86.exe` on 32-bit Windows) for GUI, or pass `--audit | --download <bcp47> | --apply <bcp47> | --replace-lpksetup [--direct] | --restore-system-files`.

## Building

### Windows (MSVC / Visual Studio 2022+)
```powershell
# 64-bit (x64)
cmake -B build-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-x64 --config Release

# 32-bit (x86)
cmake -B build-x86 -G "Visual Studio 17 2022" -A Win32
cmake --build build-x86 --config Release
```

### Cross-Compiling Windows x64 & x86 on Linux (MinGW-w64)
```bash
# 64-bit -> build-win64/LangSwitch-x64.exe
cmake -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win64

# 32-bit -> build-win32/LangSwitch-x86.exe
cmake -B build-win32 -G Ninja -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win32
```

### Host Unit Tests (Linux or Windows)
```bash
cmake -B build-tests -G Ninja
cmake --build build-tests --target langswitch_tests
ctest --test-dir build-tests --output-on-failure
```
