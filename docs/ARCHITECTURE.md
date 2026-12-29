# LangSwitch Architecture Notes

## 1. Inline Download & Verification Pipeline
- All downloads run inside `LangSwitch.exe` via `winhttp.dll` (`src/core/net_fe3.cpp`) into `%ProgramData%\LangSwitch\Cache\`.
- Partial files use `.part` + HTTP `Range: bytes=<offset>-` headers so users can pause/resume across sessions.
- Signed Microsoft FE3 CDN URLs carry an expiration Unix timestamp (`P1=`). Before resuming a paused download, `download_file_inline()` checks `parse_cdn_url_expiry()` and invokes `refresh_url_fn` (`GetExtendedUpdateInfo2`) if within 30 seconds of expiry.
- Every downloaded payload is hashed with Windows CNG (`bcrypt.dll` SHA-256) and checked via `WinVerifyTrust` (`WINTRUST_ACTION_GENERIC_VERIFY_V2`).

## 2. Microsoft FE3 SOAP 1.2 Store-Free LXP & CBS Pipeline
1. Map BCP-47 tag -> Store Product ID -> `WuCategoryId` via `displaycatalog.mp.microsoft.com`, automatically falling back to deterministic `PackageFamilyName` (`Microsoft.LanguageExperiencePack<bcp47>_8wekyb3d8bbwe`) lookup when needed.
2. `POST https://fe3cr.delivery.mp.microsoft.com/ClientWebService/client.asmx` (`GetCookie`) -> encrypted session cookie.
3. `POST .../client.asmx` (`SyncUpdates`) with `FilterAppCategoryIds` + baseline `InstalledNonLeafUpdateIDs` + OS build/arch `DeviceAttributes` -> filter revisions by host architecture (`arm64` checked before `arm`, `neutral` always kept).
4. `POST .../client.asmx/secured` (`GetExtendedUpdateInfo2`) -> pre-signed CDN URLs for `.appx` / `.msix` packages.
5. **CBS Language Packs:** On Windows 8 / 8.1 (x86 & x64), downloads pinned official `download.windowsupdate.com` `lp.cab` files inline. On Windows 10 / 11, queries WU FE3 (`fe3.delivery.mp.microsoft.com`) and extracts `.esd` payloads in-process via dynamically loaded `wimgapi.dll`.

## 3. Power-Safe Single Language Clean Swap
1. Query `SLGetWindowsInformationDWORD(L"Kernel-MUI-Number-Allowed")` via `slc.dll`.
2. Save pre-flight JSON snapshot under `%ProgramData%\LangSwitch\Snapshots\`.
3. Install target CBS `.cab` (`DismAddPackage`), provision LXP (`Add-ProvisionedAppxPackage`), and add Basic FOD (`DismAddCapability`).
4. Run `control.exe intl.cpl,,/f:"<temp.xml>"` (`urn:longhornGlobalizationUnattend`) + update `HKCU\Control Panel\International\User Profile\Languages`.
5. Only after steps 3–4 succeed, remove the previous CBS language pack (`DismRemovePackage`) so Single Language systems never end up with 0 installed packs.

## 4. System File Replacement (`lpksetup.exe`)
LangSwitch supports replacing Windows' built-in `lpksetup.exe` wizard with two reversible modes (`src/core/sys_replace.cpp`):
- **IFEO Interception (Recommended / SFC-Clean):** Stages `LangSwitch` to `%ProgramData%\LangSwitch\bin\LangSwitch.exe` and registers `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\lpksetup.exe` -> `Debugger = "<path>" --lpksetup-compat`. Passes `sfc /scannow` and works with Secure Boot.
- **Direct `System32\lpksetup.exe` Replacement:** Elevates `SeTakeOwnershipPrivilege`/`SeBackupPrivilege`/`SeRestorePrivilege`, saves a SHA-256-verified backup of Microsoft's original binary to `%ProgramData%\LangSwitch\Backups\lpksetup.exe.orig` (never overwriting an existing `.orig` backup), takes ownership via `SetNamedSecurityInfoW`, swaps `LangSwitch` in place, and supports 1-click restoration (`--restore-system-files`).
- **CLI Compatibility Shim:** `parse_lpksetup_args()` handles `/i`, `/u`, `/p`, `/r`, `/s`, `/f` switches (and strips IFEO's prepended `lpksetup.exe` path) so Windows and admin scripts continue working seamlessly.

## 5. Zero-ODT Office Click-to-Run Engine
1. Audit `HKLM\SOFTWARE\Microsoft\Office\ClickToRun\Configuration` (64-bit & 32-bit views) for `VersionToReport`, `Platform`, `CDNBaseUrl`, `ProductReleaseIds`, `ClientCulture`, and `ExecutingScenario`.
2. Download `v64_<ver>.cab` (or `v32`), extract `VersionDescriptor.xml` in-process via `cabinet.dll` (`FDICopy`), and stream language delta files (`i64<lcid>.cab`, `s64<lcid>.cab`, `stream.x64.<lang>.dat`) into `%ProgramData%\LangSwitch\Cache\Office\<ver>\Office\Data\`.
3. Run the machine's own `OfficeClickToRun.exe` with `sourcetype=Local baseurl="<cache>" productstoadd=LanguagePack.16_<lang>_x-none` (or `ProofingTools.16_<lang>_x-none`), then update `HKCU\Software\Microsoft\Office\16.0\Common\LanguageResources`.

## 6. 64-bit (`x64`) & 32-bit (`x86`) Architecture Matching
`DismApi.dll` requires matching process bitness. LangSwitch builds both `LangSwitch-x64.exe` and `LangSwitch-x86.exe` as zero-dependency static executables and warns in the GUI header if the 32-bit binary is launched under WoW64 on 64-bit Windows.
