param(
    [string]$BinaryDir = "dist",
    [switch]$IncludeNetwork
)

$ErrorActionPreference = "Stop"

function Invoke-Checked {
    param(
        [string]$Label,
        [string]$ExePath,
        [string[]]$ArgsList,
        [string[]]$MustContain = @()
    )

    Write-Host "`n--- [$Label] $ExePath $($ArgsList -join ' ') ---" -ForegroundColor Cyan
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path $ExePath).Path
    $psi.Arguments = ($ArgsList -join ' ')
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true

    $proc = [System.Diagnostics.Process]::Start($psi)
    $stdout = $proc.StandardOutput.ReadToEnd()
    $stderr = $proc.StandardError.ReadToEnd()
    if (-not $proc.WaitForExit(60000)) {
        $proc.Kill()
        throw "[$Label] Timed out after 60s"
    }

    if ($stdout) { Write-Host $stdout.TrimEnd() }
    if ($stderr) { Write-Host $stderr.TrimEnd() -ForegroundColor Yellow }

    if ($proc.ExitCode -ne 0) {
        throw "[$Label] Failed with exit code $($proc.ExitCode)"
    }
    foreach ($needle in $MustContain) {
        if ($stdout -notmatch [regex]::Escape($needle)) {
            throw "[$Label] Missing expected output: '$needle'"
        }
    }
    Write-Host "[OK] $Label" -ForegroundColor Green
}

$resolvedDir = (Resolve-Path $BinaryDir).Path
Write-Host "Running LangSwitch Windows Smoke Tests in: $resolvedDir" -ForegroundColor Cyan

# 1. Verify PE metadata & version resources for every present binary
$expectedBins = @("LangSwitch-x64.exe", "LangSwitch-x86.exe", "LangSwitch.exe")
foreach ($bin in $expectedBins) {
    $full = Join-Path $resolvedDir $bin
    if (-not (Test-Path $full)) {
        throw "Missing required binary: $full"
    }
    $fi = Get-Item $full
    $vi = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($full)
    Write-Host ("[PE] {0}: {1:N0} bytes | FileVersion={2} | Product={3}" -f $bin, $fi.Length, $vi.FileVersion, $vi.ProductName)
    if ($fi.Length -lt 32768) {
        throw "$bin is unexpectedly small ($($fi.Length) bytes)"
    }
    if ($vi.ProductName -ne "LangSwitch") {
        throw "$bin has unexpected ProductName '$($vi.ProductName)'"
    }
}

$expectedShims = @("langswitch_shim-x64.dll", "langswitch_shim-x86.dll")
foreach ($dll in $expectedShims) {
    $full = Join-Path $resolvedDir $dll
    if (-not (Test-Path $full)) {
        throw "Missing required shim DLL: $full"
    }
    $fi = Get-Item $full
    Write-Host ("[PE] {0}: {1:N0} bytes" -f $dll, $fi.Length)
    if ($fi.Length -lt 16384) {
        throw "$dll is unexpectedly small ($($fi.Length) bytes)"
    }
}

$x64  = Join-Path $resolvedDir "LangSwitch-x64.exe"
$x86  = Join-Path $resolvedDir "LangSwitch-x86.exe"
$stub = Join-Path $resolvedDir "LangSwitch.exe"

# 2. Direct x64 CLI audit & full Win32 GUI/crypto/profile/Tier-3/Tray smoke suite
Invoke-Checked -Label "x64 --audit" -ExePath $x64 -ArgsList @("--audit") -MustContain @(
    "LangSwitch v0.5.0 System Audit",
    "Build: 64-bit (x64)",
    "Active UI:"
)
Invoke-Checked -Label "x64 --smoke-test" -ExePath $x64 -ArgsList @("--smoke-test") -MustContain @(
    "[PASS] OS Audit:",
    "[PASS] Win32 GUI & Icon:",
    "[PASS] WinVerifyTrust Authenticode:",
    "[PASS] BCrypt SHA-256:",
    "[PASS] .langkit Verified Import:",
    "[PASS] .langkit Tamper Rejection:",
    "[PASS] Profile Save/List/Delete:",
    "[PASS] Per-App Locale Launcher:",
    "[PASS] Static .mui Compiler:",
    "[PASS] Live IAT Shim DLL:",
    "[PASS] Taskbar Tray Flyout:",
    "ALL PASSED"
)

# 3. Direct x86 (WoW64) CLI audit & full Win32 GUI/crypto/profile/Tier-3/Tray smoke suite
Invoke-Checked -Label "x86 --audit" -ExePath $x86 -ArgsList @("--audit") -MustContain @(
    "LangSwitch v0.5.0 System Audit",
    "Build: 32-bit (x86)",
    "Active UI:"
)
Invoke-Checked -Label "x86 --smoke-test" -ExePath $x86 -ArgsList @("--smoke-test") -MustContain @(
    "[PASS] Win32 GUI & Icon:",
    "[PASS] .langkit Tamper Rejection:",
    "[PASS] Static .mui Compiler:",
    "[PASS] Live IAT Shim DLL:",
    "[PASS] Taskbar Tray Flyout:",
    "ALL PASSED"
)

# 4. Universal LangSwitch.exe stub -> auto-dispatch to native x64 + handle inheritance
Invoke-Checked -Label "Universal Stub --audit" -ExePath $stub -ArgsList @("--audit") -MustContain @(
    "LangSwitch v0.5.0 System Audit",
    "Build: 64-bit (x64)"
)
Invoke-Checked -Label "Universal Stub --smoke-test" -ExePath $stub -ArgsList @("--smoke-test") -MustContain @(
    "ALL PASSED"
)

# 5. Non-destructive CLI commands (--help & --reclaim)
Invoke-Checked -Label "x64 --help" -ExePath $x64 -ArgsList @("--help") -MustContain @(
    "LangSwitch v0.5.0 CLI Usage:"
)
Invoke-Checked -Label "x64 --reclaim" -ExePath $x64 -ArgsList @("--reclaim") -MustContain @(
    "Reclaimed"
)

# 6. Optional live Microsoft FE3 SOAP 1.2 + DisplayCatalog CDN resolution probe
if ($IncludeNetwork) {
    Write-Host "`n--- [Live Microsoft FE3 CDN Probe] ---" -ForegroundColor Cyan
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $x64
    $psi.Arguments = "--smoke-test-net"
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    $out = $p.StandardOutput.ReadToEnd()
    $err = $p.StandardError.ReadToEnd()
    $p.WaitForExit(90000) | Out-Null
    Write-Host $out.TrimEnd()
    if ($err) { Write-Host $err.TrimEnd() -ForegroundColor Yellow }
    if ($p.ExitCode -ne 0) {
        Write-Warning "Live Microsoft FE3 CDN probe returned non-zero (exit $($p.ExitCode)) — external Microsoft CDN may be rate-limiting runner IP."
    } else {
        Write-Host "[OK] Live Microsoft FE3 CDN Probe passed!" -ForegroundColor Green
    }
}

Write-Host "`nAll LangSwitch Windows smoke tests passed!" -ForegroundColor Green
