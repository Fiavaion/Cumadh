<#
.SYNOPSIS
    Cumadh's fresh-image smoke test, run from the kit folder that prepare_kit.ps1 makes: on a
    clean Windows 11 lab machine (elevated PowerShell) or as Windows Sandbox's logon command
    (cumadh_fresh_image.wsb). PRD M6 must "Fresh Windows 11 lab image: silent install, launch,
    sculpt, save, reopen - scripted smoke test".

.DESCRIPTION
    Runs msi_smoke.ps1 from the kit on the kit's MSI and mesh: silent install, the installed
    app's smoke tests (including the two-process --smoke-workflow import, sculpt, save, quit
    and reopen) with a PATH of Windows' own folders only, silent uninstall. Everything goes to
    <kit>\logs; the verdict is the first line of <kit>\logs\result.txt:

      PASS       every check passed: the machine runs Cumadh end to end.
      NO-VULKAN  install, uninstall and the file-type checks passed, and every failed run is
                 the installed app reporting that Vulkan is missing or too old (exit 3 or 5):
                 it started, so its DLLs are all there, but this machine (Windows Sandbox: no
                 Vulkan driver) cannot run the GPU part. Repeat on a lab machine.
      FAIL       anything else, listed below the verdict (exit -1073741515 = 0xC0000135, a DLL
                 not found: the package is missing a file a clean machine lacks).

    The script's exit code is 0 for PASS, 2 for NO-VULKAN and 1 for FAIL.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$kit = $PSScriptRoot
$logs = Join-Path $kit 'logs'
New-Item -ItemType Directory -Force $logs | Out-Null
$resultFile = Join-Path $logs 'result.txt'

function Write-Result([string]$verdict, [string[]]$details) {
    Set-Content -Path $resultFile -Encoding utf8 -Value (@($verdict) + $details)
    Write-Host "fresh-image smoke: $verdict"
    $details | ForEach-Object { Write-Host "  $_" }
}

$msi = Get-ChildItem $kit -Filter 'Cumadh-*-x64.msi' | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $msi) {
    Write-Result 'FAIL' @("no Cumadh-*-x64.msi in $kit")
    exit 1
}
$machine = Get-CimInstance Win32_OperatingSystem
$gpus = (Get-CimInstance Win32_VideoController | ForEach-Object { "$($_.Name) (driver $($_.DriverVersion))" }) -join '; '
$vulkanLoader = Test-Path (Join-Path $env:SystemRoot 'System32\vulkan-1.dll')
$about = @(
    "machine: $env:COMPUTERNAME, $($machine.Caption) $($machine.Version), user $env:USERNAME",
    "GPU: $gpus",
    "Vulkan loader (System32\vulkan-1.dll): $(if ($vulkanLoader) { 'present' } else { 'absent' })",
    "MSI: $($msi.Name)"
)

$output = Join-Path $logs 'msi_smoke.txt'
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $kit 'msi_smoke.ps1') `
    -Msi $msi.FullName -Mesh (Join-Path $kit 'quad_sphere.obj') -LogDir $logs | Tee-Object -FilePath $output
$code = $LASTEXITCODE

$failures = @(Get-Content $output | Where-Object { $_ -match '^\s+FAIL\s+' } | ForEach-Object { $_.Trim() })
if ($code -eq 0 -and $failures.Count -eq 0) {
    Write-Result 'PASS' $about
    exit 0
}
$noVulkan = $failures.Count -gt 0
foreach ($line in $failures) {
    if ($line -notmatch '^FAIL\s+installed cumadh\.exe .*: exit (3|5)$') { $noVulkan = $false }
}
if ($noVulkan) {
    Write-Result 'NO-VULKAN' ($about + $failures)
    exit 2
}
if ($failures.Count -eq 0) { $failures = @("msi_smoke.ps1 exit code $code; see msi_smoke.txt") }
Write-Result 'FAIL' ($about + $failures)
exit 1
