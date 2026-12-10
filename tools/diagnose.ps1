#Requires -RunAsAdministrator
<#
  Exile RR — System Diagnostic
  Run as Administrator. Results are printed and saved to diagnose_results.txt.
#>

# Self-elevation
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Start-Process powershell.exe -Verb RunAs -ArgumentList "-ExecutionPolicy Bypass -File `"$PSCommandPath`""
    exit
}

$outFile = Join-Path $PSScriptRoot "diagnose_results.txt"
$lines   = [System.Collections.Generic.List[string]]::new()

function Out-Line {
    param([string]$Text)
    Write-Host $Text
    $lines.Add($Text)
}

function Out-Header {
    param([string]$Title)
    Out-Line ""
    Out-Line "=============================="
    Out-Line "  $Title"
    Out-Line "=============================="
}

Out-Line "Exile RR System Diagnostic"
Out-Line "Generated: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')"
Out-Line "Computer:  $env:COMPUTERNAME"
Out-Line "User:      $env:USERNAME"

# ── 1. OS Version ──
Out-Header "1. Operating System"
try {
    $prod = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion").ProductName
    $build = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion").CurrentBuildNumber
    $edition = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion").EditionID
    $ubr = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion").UBR
    Out-Line "  Product:  $prod"
    Out-Line "  Build:    $build.$ubr"
    Out-Line "  Edition:  $edition"
} catch {
    Out-Line "  ERROR: Could not read OS info"
}

# ── 2. Secure Boot ──
Out-Header "2. Secure Boot"
try {
    $sb = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\SecureBoot\State" -ErrorAction Stop).UEFISecureBootEnabled
    if ($sb -eq 1) {
        Out-Line "  State:    ON  [!!] Must be disabled in BIOS"
    } else {
        Out-Line "  State:    OFF [OK]"
    }
} catch {
    Out-Line "  State:    Not available (likely OFF) [OK]"
}

# ── 3. HVCI / Memory Integrity ──
Out-Header "3. Memory Integrity (HVCI)"
try {
    $hvci = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity" -ErrorAction Stop).Enabled
    if ($hvci -eq 1) {
        Out-Line "  State:    ON  [!!] Must be disabled"
        Out-Line "  Fix:      Settings > Device Security > Core Isolation > Memory Integrity > OFF"
    } else {
        Out-Line "  State:    OFF [OK]"
    }
} catch {
    Out-Line "  State:    Not configured (OFF) [OK]"
}

# ── 4. VBS ──
Out-Header "4. Virtualization-Based Security (VBS)"
try {
    $vbs = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard" -ErrorAction Stop).EnableVirtualizationBasedSecurity
    $dg  = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard" -ErrorAction Stop).Enabled
    Out-Line "  VBS:          $(if ($vbs -eq 0) {'OFF [OK]'} elseif ($null -eq $vbs) {'Not set (default ON) [!!]'} else {'ON [!!]'})"
    Out-Line "  DeviceGuard:  $(if ($dg -eq 0) {'OFF [OK]'} elseif ($null -eq $dg) {'Not set [!!]'} else {'ON [!!]'})"
} catch {
    Out-Line "  State:    Key not present [OK]"
}

# ── 5. Vulnerable Driver Blocklist ──
Out-Header "5. Vulnerable Driver Blocklist"
$blPath  = "HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy"
$blName  = "VulnerableDriverBlocklistEnable"
try {
    $blVal = (Get-ItemProperty $blPath -ErrorAction Stop).$blName
    if ($null -eq $blVal) {
        Out-Line "  Value:    MISSING (defaults to ON) [!!]"
        Out-Line "  Fix:      reg add `"HKLM\SYSTEM\CurrentControlSet\Control\CI\Policy`" /v VulnerableDriverBlocklistEnable /t REG_DWORD /d 0 /f"
    } elseif ($blVal -eq 0) {
        Out-Line "  Value:    0 (OFF) [OK]"
    } else {
        Out-Line "  Value:    $blVal (ON) [!!]"
        Out-Line "  Fix:      reg add `"HKLM\SYSTEM\CurrentControlSet\Control\CI\Policy`" /v VulnerableDriverBlocklistEnable /t REG_DWORD /d 0 /f"
    }
} catch {
    Out-Line "  Key:      CI\Policy not present (defaults to ON) [!!]"
    Out-Line "  Fix:      reg add `"HKLM\SYSTEM\CurrentControlSet\Control\CI\Policy`" /v VulnerableDriverBlocklistEnable /t REG_DWORD /d 0 /f"
}
# Also check old wrong path
try {
    $oldVal = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\CI\Config" -ErrorAction Stop).$blName
    if ($null -ne $oldVal) {
        Out-Line "  Note:     CI\Config path also has value=$oldVal (legacy, not effective on 19041+)"
    }
} catch {}

# ── 6. Code Integrity Policy Files ──
Out-Header "6. Code Integrity Policy Files"
$sipolicy = "C:\Windows\System32\CodeIntegrity\SIPolicy.p7b"
$drvpolicy = "C:\Windows\System32\CodeIntegrity\driversipolicy.p7b"
Out-Line "  SIPolicy.p7b:          $(if (Test-Path $sipolicy) {'EXISTS [!!] May block unsigned drivers'} else {'Not found [OK]'})"
Out-Line "  driversipolicy.p7b:    $(if (Test-Path $drvpolicy) {'EXISTS [!!] Driver-specific CI policy active'} else {'Not found [OK]'})"

# ── 7. Defender ASR Rule ──
Out-Header "7. Defender ASR Rule (Vulnerable Driver Block)"
$asrGuid = "56a863a9-875e-4185-98a7-b882c64b5ce5"
$asrPath = "HKLM:\SOFTWARE\Policies\Microsoft\Windows Defender\Windows Defender Exploit Guard\ASR\Rules"
try {
    $asrVal = (Get-ItemProperty $asrPath -ErrorAction Stop).$asrGuid
    if ($null -eq $asrVal) {
        Out-Line "  Rule:     Not configured [OK]"
    } elseif ($asrVal -eq 1) {
        Out-Line "  Rule:     BLOCK MODE [!!] This blocks vulnerable driver loading"
        Out-Line "  Fix:      Set-MpPreference -AttackSurfaceReductionRules_Ids $asrGuid -AttackSurfaceReductionRules_Actions Disabled"
    } elseif ($asrVal -eq 6) {
        Out-Line "  Rule:     WARN MODE [!] May interfere"
    } elseif ($asrVal -eq 2) {
        Out-Line "  Rule:     AUDIT MODE [OK]"
    } else {
        Out-Line "  Rule:     Value=$asrVal (unknown)"
    }
} catch {
    Out-Line "  Rule:     Not configured [OK]"
}
# Also check via MpPreference
try {
    $mpIds = (Get-MpPreference -ErrorAction Stop).AttackSurfaceReductionRules_Ids
    $mpAct = (Get-MpPreference -ErrorAction Stop).AttackSurfaceReductionRules_Actions
    if ($mpIds) {
        for ($i = 0; $i -lt $mpIds.Count; $i++) {
            if ($mpIds[$i] -eq $asrGuid) {
                $action = switch ($mpAct[$i]) { 0 {"Disabled"} 1 {"Block"} 2 {"Audit"} 6 {"Warn"} default {"Unknown($($mpAct[$i]))"} }
                Out-Line "  MpPref:   $action $(if ($mpAct[$i] -eq 1) {'[!!]'} else {'[OK]'})"
            }
        }
    }
} catch {}

# ── 8. EasyAntiCheat ──
Out-Header "8. Easy Anti-Cheat"
$eacServices = @("EasyAntiCheat", "EasyAntiCheat_EOS")
foreach ($svc in $eacServices) {
    try {
        $s = Get-Service $svc -ErrorAction Stop
        Out-Line "  $svc`:  $($s.Status)"
    } catch {
        Out-Line "  $svc`:  Not installed"
    }
}
$steamCommon = "C:\Program Files (x86)\Steam\steamapps\common\Rob Run"
$protGame = Join-Path $steamCommon "start_protected_game.exe"
Out-Line "  start_protected_game.exe:  $(if (Test-Path $protGame) {'Present'} else {'Not found'})"
$eacFolder = Join-Path $steamCommon "EasyAntiCheat"
Out-Line "  EAC folder:                $(if (Test-Path $eacFolder) {'Present'} else {'Not found'})"

# ── 9. Boot Configuration ──
Out-Header "9. Boot Configuration (bcdedit)"
try {
    $bcd = bcdedit /enum "{current}" 2>&1
    $ts = ($bcd | Select-String "testsigning").Line
    $nic = ($bcd | Select-String "nointegritychecks").Line
    $hvl = ($bcd | Select-String "hypervisorlaunchtype").Line
    if ($ts)  { Out-Line "  $($ts.Trim())" } else { Out-Line "  testsigning:          Not set (default No)" }
    if ($nic) { Out-Line "  $($nic.Trim())" } else { Out-Line "  nointegritychecks:    Not set (default No)" }
    if ($hvl) { Out-Line "  $($hvl.Trim())" } else { Out-Line "  hypervisorlaunchtype: Not set (default Auto)" }
} catch {
    Out-Line "  ERROR: Could not run bcdedit (requires admin)"
}

# ── 10. Windows Defender ──
Out-Header "10. Windows Defender"
try {
    $mp = Get-MpPreference -ErrorAction Stop
    Out-Line "  RealTimeProtection:    $(if ($mp.DisableRealtimeMonitoring) {'DISABLED [OK]'} else {'ENABLED [!!]'})"
    Out-Line "  BehaviorMonitoring:    $(if ($mp.DisableBehaviorMonitoring) {'DISABLED [OK]'} else {'ENABLED [!!]'})"
} catch {
    Out-Line "  Defender:  Could not query (may be disabled via policy)"
}
# Policy-level disable
try {
    $das = (Get-ItemProperty "HKLM:\SOFTWARE\Policies\Microsoft\Windows Defender" -ErrorAction Stop).DisableAntiSpyware
    Out-Line "  DisableAntiSpyware:    $(if ($das -eq 1) {'YES (policy disabled) [OK]'} else {'NO [!!]'})"
} catch {
    Out-Line "  DisableAntiSpyware:    Not set via policy"
}
try {
    $drt = (Get-ItemProperty "HKLM:\SOFTWARE\Policies\Microsoft\Windows Defender\Real-Time Protection" -ErrorAction Stop).DisableRealtimeMonitoring
    Out-Line "  Policy RT Monitoring:  $(if ($drt -eq 1) {'DISABLED [OK]'} else {'ENABLED [!!]'})"
} catch {
    Out-Line "  Policy RT Monitoring:  Not set via policy"
}

# ── 11. Third-Party Antivirus ──
Out-Header "11. Third-Party Antivirus"
$avKeys = @(
    @{Name="Kaspersky";    Path="HKLM:\SOFTWARE\Kaspersky Lab"},
    @{Name="Norton";       Path="HKLM:\SOFTWARE\Norton"},
    @{Name="McAfee";       Path="HKLM:\SOFTWARE\McAfee"},
    @{Name="Avast";        Path="HKLM:\SOFTWARE\Avast Software"},
    @{Name="AVG";          Path="HKLM:\SOFTWARE\AVG"},
    @{Name="Bitdefender";  Path="HKLM:\SOFTWARE\Bitdefender"},
    @{Name="ESET";         Path="HKLM:\SOFTWARE\ESET"},
    @{Name="Malwarebytes"; Path="HKLM:\SOFTWARE\Malwarebytes"},
    @{Name="Webroot";      Path="HKLM:\SOFTWARE\WRData"},
    @{Name="Trend Micro";  Path="HKLM:\SOFTWARE\TrendMicro"}
)
$foundAV = $false
foreach ($av in $avKeys) {
    if (Test-Path $av.Path) {
        Out-Line "  [!!] $($av.Name) DETECTED — uninstall for best results"
        $foundAV = $true
    }
}
if (-not $foundAV) {
    Out-Line "  None detected [OK]"
}

# ── 12. Kernel DMA Protection ──
Out-Header "12. Kernel DMA Protection"
try {
    $dma = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DmaSecurity" -ErrorAction Stop).DmaProtectionEnabled
    if ($dma -eq 1) {
        Out-Line "  State:    ON [!!] Disable in BIOS (DMA Protection / IOMMU)"
    } else {
        Out-Line "  State:    OFF [OK]"
    }
} catch {
    Out-Line "  State:    Not configured (OFF) [OK]"
}

# ── 13. Hypervisor ──
Out-Header "13. Hypervisor"
try {
    $hvSvc = Get-Service "hvservice" -ErrorAction Stop
    Out-Line "  hvservice:  $($hvSvc.Status) / Start=$($hvSvc.StartType)"
} catch {
    Out-Line "  hvservice:  Not installed [OK]"
}
try {
    $hvlType = (bcdedit /enum "{current}" 2>&1 | Select-String "hypervisorlaunchtype").Line
    if ($hvlType) {
        Out-Line "  Launch:     $($hvlType.Trim())"
    }
} catch {}

# ── Summary ──
Out-Header "SUMMARY"
$issues = @()
# Collect issues
try { $sb2 = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\SecureBoot\State" -EA Stop).UEFISecureBootEnabled; if ($sb2 -eq 1) { $issues += "Secure Boot ON" } } catch {}
try { $hv2 = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity" -EA Stop).Enabled; if ($hv2 -eq 1) { $issues += "HVCI ON" } } catch {}
try { $vb2 = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DeviceGuard" -EA Stop).EnableVirtualizationBasedSecurity; if ($vb2 -ne 0) { $issues += "VBS ON" } } catch {}
try { $bl2 = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy" -EA Stop).VulnerableDriverBlocklistEnable; if ($null -eq $bl2 -or $bl2 -ne 0) { $issues += "Driver Blocklist ON" } } catch { $issues += "Driver Blocklist ON (key missing)" }
try { $dm2 = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\DmaSecurity" -EA Stop).DmaProtectionEnabled; if ($dm2 -eq 1) { $issues += "Kernel DMA ON" } } catch {}
if (Test-Path $drvpolicy) { $issues += "driversipolicy.p7b present" }

if ($issues.Count -eq 0) {
    Out-Line "  All checks passed. System should be compatible."
} else {
    Out-Line "  $($issues.Count) issue(s) found:"
    foreach ($iss in $issues) {
        Out-Line "    [!!] $iss"
    }
}

Out-Line ""
Out-Line "Report saved to: $outFile"

# Save
$lines | Out-File -FilePath $outFile -Encoding UTF8
Write-Host ""
Write-Host "Press any key to close..." -ForegroundColor DarkGray
$null = $Host.UI.RawUI.ReadKey("NoEcho,IncludeKeyDown")
