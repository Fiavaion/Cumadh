<#
.SYNOPSIS
    Assembles the fresh-image smoke kit: a folder to copy onto a clean Windows 11 machine (or
    to map into Windows Sandbox) that installs Cumadh's MSI, runs the installed app's smoke tests
    and uninstalls it (docs/user/install-windows.md, "Fresh-image smoke test").

.DESCRIPTION
    Run from a repository checkout after tools\package_windows.py:

        powershell -ExecutionPolicy Bypass -File packaging\windows\sandbox\prepare_kit.ps1 [-Out C:\CumadhKit]

    The kit holds the MSI, tools\msi_smoke.ps1, tests\data\quad_sphere.obj (the mesh the
    workflow smoke imports), run_fresh_image_smoke.ps1 and cumadh_fresh_image.wsb with the kit's
    own folder as its HostFolder. Nothing else is needed on the target machine.

.PARAMETER Msi
    The MSI to put in the kit. Default: the newest dist\Cumadh-*-x64.msi.
.PARAMETER Out
    The kit folder (created; its old logs are removed). Default: C:\CumadhKit.
#>
[CmdletBinding()]
param(
    [string]$Msi,
    [string]$Out = 'C:\CumadhKit'
)

$ErrorActionPreference = 'Stop'
$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')

if (-not $Msi) {
    $Msi = Get-ChildItem (Join-Path $repoRoot 'dist') -Filter 'Cumadh-*-x64.msi' -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime | Select-Object -Last 1 -ExpandProperty FullName
    if (-not $Msi) { throw 'No MSI given and none in dist\; run tools\package_windows.py first.' }
}
$Msi = (Resolve-Path $Msi).Path

New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
Get-ChildItem $Out -Filter 'Cumadh-*-x64.msi' | Remove-Item -Force
$logs = Join-Path $Out 'logs'
if (Test-Path $logs) { Remove-Item -Recurse -Force $logs }

Copy-Item $Msi $Out
Copy-Item (Join-Path $repoRoot 'tools\msi_smoke.ps1') $Out
Copy-Item (Join-Path $repoRoot 'tests\data\quad_sphere.obj') $Out
Copy-Item (Join-Path $PSScriptRoot 'run_fresh_image_smoke.ps1') $Out

# The sandbox config with this kit's folder as the host side (the sandbox side stays
# C:\CumadhKit, where the logon command looks).
[xml]$config = Get-Content -Raw (Join-Path $PSScriptRoot 'cumadh_fresh_image.wsb')
$config.Configuration.MappedFolders.MappedFolder.HostFolder = $Out
$config.Save((Join-Path $Out 'cumadh_fresh_image.wsb'))

Write-Host "Kit ready in $Out ($(Split-Path -Leaf $Msi))."
Write-Host "  Windows Sandbox: double-click $(Join-Path $Out 'cumadh_fresh_image.wsb'), wait for logs\result.txt."
Write-Host "  Lab machine: copy the folder, then from an elevated PowerShell run"
Write-Host "    powershell -ExecutionPolicy Bypass -File <kit>\run_fresh_image_smoke.ps1"
