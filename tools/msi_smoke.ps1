<#
.SYNOPSIS
    Install smoke test of Cumadh's MSI: silent install, the installed app's smoke tests,
    silent uninstall (PRD M6 must "Fresh Windows 11 lab image: silent install, launch,
    sculpt, save, reopen - scripted smoke test"; ADR-027).

.DESCRIPTION
    Run from an elevated PowerShell on a machine with a Vulkan 1.3 GPU and no Cumadh installed:

        powershell -ExecutionPolicy Bypass -File tools\msi_smoke.ps1 [-Msi dist\Cumadh-0.0.1-x64.msi]

    1. msiexec /i <msi> /qn /l*v: checks cumadh.exe, the Start-menu shortcut, the .cumadh file type
       and the Add/Remove Programs entry are there.
    2. Runs the INSTALLED cumadh.exe with a PATH of only Windows' own folders (so every DLL must
       come from the install folder), once per smoke mode, each checked by exit code 0:
         --smoke                     launch: the window presents Vulkan-cleared frames
         --smoke-render <mesh>       import a mesh file from disk and render it   (with -Mesh)
         --smoke-concurrency <mesh>  import, then sculpt strokes through the stroke worker,
                                     undo and levels                              (with -Mesh)
         --smoke-tablet              pen, eraser and mouse input reach the recorder
         --smoke-project             a sculpted multires scene saved as .cumadh and reopened bit
                                     for bit, map extraction, FBX export
         --smoke-workflow <mesh>     the student's path, process 1: import, Shift+D twice,
                                     Sculpt strokes through the stroke worker, Save as
                                     workflow.cumadh with a fingerprint, close the window (with -Mesh)
         --smoke-workflow-reopen     process 2: open that .cumadh as Explorer's open verb does (the
                                     file as the argument) and compare it with the fingerprint
    3. msiexec /x <msi> /qn /l*v: checks the install folder, shortcut, file type and
       Add/Remove Programs entry are gone.

    The smoke modes switch Qt to its test locations (%LOCALAPPDATA%\qttest\Cumadh), so the
    user's own settings and logs in %LOCALAPPDATA%\Cumadh are never touched; the script checks
    that folder is unchanged. Logs (msiexec and each smoke's output) go to -LogDir.

.PARAMETER Msi
    The MSI to test. Default: the newest dist\Cumadh-*-x64.msi.
.PARAMETER Mesh
    A mesh file for the import smokes. Default: tests\data\quad_sphere.obj when the script
    runs from a repository checkout, else quad_sphere.obj next to this script (the fresh-image
    kit, packaging\windows\sandbox); on a lab machine pass any OBJ, or leave it out to skip
    the runs that import.
.PARAMETER LogDir
    Where the logs go. Default: build\msi_smoke in a checkout, else %TEMP%\cumadh_msi_smoke.
#>
[CmdletBinding()]
param(
    [string]$Msi,
    [string]$Mesh,
    [string]$LogDir
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$productName = "Cr$([char]0x00E9)" # "Cr" + e-acute, written so the script's own encoding does not matter
$installDir = Join-Path $env:ProgramFiles 'Cumadh'
$installedExe = Join-Path $installDir 'cumadh.exe'
$shortcut = Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs\$productName.lnk"
$userDataDir = Join-Path $env:LOCALAPPDATA 'Cumadh'

if (-not $Msi) {
    $Msi = Get-ChildItem (Join-Path $repoRoot 'dist') -Filter 'Cumadh-*-x64.msi' -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime | Select-Object -Last 1 -ExpandProperty FullName
    if (-not $Msi) { throw 'No MSI given and none in dist\; run tools\package_windows.py first.' }
}
$Msi = (Resolve-Path $Msi).Path
if (-not $PSBoundParameters.ContainsKey('Mesh')) {
    foreach ($candidate in @((Join-Path $repoRoot 'tests\data\quad_sphere.obj'),
                             (Join-Path $PSScriptRoot 'quad_sphere.obj'))) {
        if (Test-Path $candidate) { $Mesh = $candidate; break }
    }
}
if (-not $LogDir) {
    $LogDir = if (Test-Path (Join-Path $repoRoot 'CMakeLists.txt')) { Join-Path $repoRoot 'build\msi_smoke' }
              else { Join-Path $env:TEMP 'cumadh_msi_smoke' }
}
New-Item -ItemType Directory -Force $LogDir | Out-Null

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run from an elevated PowerShell: a per-machine MSI needs administrator rights.'
}
if (Test-Path $installedExe) {
    throw "$productName is already installed in $installDir; uninstall it first (this test removes what it installs)."
}

$failures = New-Object System.Collections.Generic.List[string]
function Check([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "  ok    $what" } else { Write-Host "  FAIL  $what"; $failures.Add($what) }
}

function Get-UserDataStamp {
    if (-not (Test-Path $userDataDir)) { return 'absent' }
    $files = Get-ChildItem $userDataDir -Recurse -File -ErrorAction SilentlyContinue
    $newest = ($files | Measure-Object -Property LastWriteTimeUtc -Maximum).Maximum
    return "$($files.Count) files, newest $newest"
}

function Get-ArpEntry {
    $roots = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
    Get-ChildItem $roots | ForEach-Object { Get-ItemProperty $_.PSPath } |
        Where-Object { $_.DisplayName -eq $productName } | Select-Object -First 1
}

function Invoke-Msiexec([string[]]$arguments, [string]$log) {
    $all = $arguments + @('/qn', '/norestart', '/l*v', "`"$log`"")
    $process = Start-Process -FilePath 'msiexec.exe' -ArgumentList $all -Wait -PassThru
    return $process.ExitCode
}

# Runs the installed cumadh.exe with Windows' folders only on PATH; returns its exit code
# (or 'timeout'). stdout and stderr go to <LogDir>\<name>.out / .err.
function Invoke-InstalledSmoke([string]$name, [string[]]$arguments, [int]$timeoutSeconds) {
    $savedPath = $env:Path
    try {
        $env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
        $quoted = $arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }
        $process = Start-Process -FilePath $installedExe -ArgumentList $quoted -PassThru `
            -WorkingDirectory $LogDir `
            -RedirectStandardOutput (Join-Path $LogDir "$name.out") -RedirectStandardError (Join-Path $LogDir "$name.err")
    } finally {
        $env:Path = $savedPath
    }
    $null = $process.Handle # keeps the exit code readable after the process ends
    if (-not $process.WaitForExit($timeoutSeconds * 1000)) {
        Stop-Process -Id $process.Id -Force
        return 'timeout'
    }
    return $process.ExitCode
}

$userDataBefore = Get-UserDataStamp
$installed = $false
Write-Host "MSI: $Msi"
Write-Host "Logs: $LogDir"
try {
    # ---- 1. Silent install ----
    Write-Host 'Install (msiexec /i /qn)'
    $code = Invoke-Msiexec @('/i', "`"$Msi`"") (Join-Path $LogDir 'install.log')
    $installed = ($code -eq 0 -or $code -eq 3010)
    Check $installed "msiexec /i exit code $code (0 or 3010)"
    if (-not $installed) { throw 'install failed; see install.log' }
    Check (Test-Path $installedExe) "$installedExe exists"
    Check (Test-Path (Join-Path $installDir 'assets\stamps\index.json')) 'assets installed'
    Check (Test-Path (Join-Path $installDir 'platforms\qwindows.dll')) 'Qt platform plugin installed'
    Check (Test-Path $shortcut) "Start-menu shortcut $shortcut"
    $progId = (Get-ItemProperty 'HKLM:\SOFTWARE\Classes\.cumadh' -ErrorAction SilentlyContinue).'(default)'
    Check ($progId -eq 'Cumadh.Project.1') ".cumadh registered to Cumadh.Project.1 (got '$progId')"
    $command = (Get-ItemProperty 'HKLM:\SOFTWARE\Classes\Cumadh.Project.1\shell\open\command' -ErrorAction SilentlyContinue).'(default)'
    Check ($command -like "*cumadh.exe*%1*") ".cumadh open verb runs cumadh.exe (got '$command')"
    $arp = Get-ArpEntry
    Check ($null -ne $arp) 'Add/Remove Programs entry'
    if ($arp) {
        Write-Host "        version $($arp.DisplayVersion), product code $($arp.PSChildName)"
    }
    # The installed cumadh.exe's version resource (src/app/cumadh.rc.in): lab tools detect an install
    # by this file version (docs/user/install-windows.md), so it must equal the package's.
    $exeVersion = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($installedExe)
    $fileVersion = "$($exeVersion.FileMajorPart).$($exeVersion.FileMinorPart).$($exeVersion.FileBuildPart)"
    $packageVersion = if ($arp) { $arp.DisplayVersion } else { '(no Add/Remove Programs entry)' }
    Check ($fileVersion -eq $packageVersion -and $exeVersion.FilePrivatePart -eq 0) `
        "cumadh.exe file version $fileVersion.$($exeVersion.FilePrivatePart) is the package's $packageVersion"
    Check ($exeVersion.ProductName -eq $productName -and $exeVersion.CompanyName -eq "$productName contributors") `
        "cumadh.exe version resource names $productName and its contributors (got '$($exeVersion.ProductName)', '$($exeVersion.CompanyName)')"
    # ARPPRODUCTICON: Windows Installer keeps the icon under its own Products key.
    $product = Get-ChildItem 'HKLM:\SOFTWARE\Classes\Installer\Products' |
        ForEach-Object { Get-ItemProperty $_.PSPath } |
        Where-Object { $_.ProductName -eq $productName } | Select-Object -First 1
    $icon = if ($product) { $product.ProductIcon } else { $null }
    Check ([bool]$icon -and (Test-Path $icon)) "Add/Remove Programs icon ($icon)"

    # ---- 2. The installed app's smoke tests ----
    $runs = New-Object System.Collections.Generic.List[object]
    $runs.Add(@('smoke', @('--smoke'), 60))
    if ($Mesh) {
        $runs.Add(@('smoke_render', @('--smoke-render', $Mesh), 180))
        $runs.Add(@('smoke_concurrency', @('--smoke-concurrency', $Mesh), 300))
    } else {
        Write-Host '  skip  --smoke-render, --smoke-concurrency and --smoke-workflow (no -Mesh)'
    }
    $runs.Add(@('smoke_tablet', @('--smoke-tablet'), 120))
    $runs.Add(@('smoke_project', @('--smoke-project'), 300))
    if ($Mesh) {
        # Two processes: the project must survive a real quit. The first run deletes any
        # earlier workflow.cumadh and fingerprint, so an old file cannot pass the second.
        $workflowDir = Join-Path $LogDir 'workflow'
        $runs.Add(@('smoke_workflow', @('--smoke-workflow', $Mesh, '--smoke-output', $workflowDir), 300))
        $runs.Add(@('smoke_workflow_reopen', @('--smoke-workflow-reopen', (Join-Path $workflowDir 'workflow.cumadh')), 180))
    }
    foreach ($run in $runs) {
        $name, $arguments, $timeout = $run
        try {
            $code = Invoke-InstalledSmoke $name $arguments $timeout
        } catch {
            $code = "not started ($($_.Exception.Message))"
        }
        $summary = Get-Content (Join-Path $LogDir "$name.out") -ErrorAction SilentlyContinue |
            Where-Object { $_ -like 'cumadh --*' } | Select-Object -Last 1
        Check ($code -eq 0) "installed cumadh.exe $($arguments -join ' '): exit $code"
        if ($summary) { Write-Host "        $summary" }
    }
} finally {
    # ---- 3. Silent uninstall ----
    if ($installed) {
        Write-Host 'Uninstall (msiexec /x /qn)'
        $code = Invoke-Msiexec @('/x', "`"$Msi`"") (Join-Path $LogDir 'uninstall.log')
        Check ($code -eq 0 -or $code -eq 3010) "msiexec /x exit code $code (0 or 3010)"
        Check (-not (Test-Path $installDir)) "$installDir removed"
        Check (-not (Test-Path $shortcut)) 'Start-menu shortcut removed'
        Check (-not (Test-Path 'HKLM:\SOFTWARE\Classes\Cumadh.Project.1')) '.cumadh file type removed'
        Check ($null -eq (Get-ArpEntry)) 'Add/Remove Programs entry removed'
    }
    $userDataAfter = Get-UserDataStamp
    Check ($userDataAfter -eq $userDataBefore) "$userDataDir untouched ($userDataAfter)"
}

if ($failures.Count -gt 0) {
    Write-Host "msi_smoke: FAIL ($($failures.Count) checks failed)"
    exit 1
}
Write-Host 'msi_smoke: PASS'
exit 0
