<#
.SYNOPSIS
    Assemble a throwaway layered runtime + fake app deployment for the B2
    smoke test.

.DESCRIPTION
    Builds, under -Root:

        runtime-src\                  the Windows embeddable distro, minus
                                      python.exe / pythonw.exe / python3XX._pth
                                      (see README "Requirements on the runtime
                                      build"), plus base.zip and
                                      Lib\site-packages\sitecustomize.py
        MyApp\
            runtime\                  junction -> runtime-src
            testmod.exe               hard link -> pym.exe
            testmod_gui.exe           hard link -> pymw.exe
            pym.exe                   copy, for the bare-name usage check (D7)
            app\                      app.pth, app.zip, testmod\, testmod_gui\
        poison\                       a directory only PYTHONPATH could reach

    Needs a working `python` on PATH (the runner's actions/setup-python) purely
    to build deterministic zips; the runtime itself never uses it.
#>
[CmdletBinding()]
param(
    # Full patch version of the embeddable distro to fetch, e.g. 3.13.11.
    [Parameter(Mandatory)][string]$PythonFull,

    # Directory holding the built pym-<x.y>-amd64.exe / pymw-<x.y>-amd64.exe.
    [Parameter(Mandatory)][string]$BinDir,

    # Throwaway directory to assemble under; recreated from scratch.
    [Parameter(Mandatory)][string]$Root
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$fixtures = Join-Path $PSScriptRoot 'fixtures'
$parts = $PythonFull.Split('.')
if ($parts.Count -ne 3) { throw "-PythonFull must be a full X.Y.Z version, got '$PythonFull'" }
$pyVer = "$($parts[0]).$($parts[1])"

$runtime = Join-Path $Root 'runtime-src'
$appRoot = Join-Path $Root 'MyApp'
$appDir = Join-Path $appRoot 'app'
$poison = Join-Path $Root 'poison'
$work = Join-Path $Root 'work'

if (Test-Path -LiteralPath $Root) { Remove-Item -LiteralPath $Root -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Root, $runtime, $appRoot, $appDir, $poison, $work | Out-Null

# --- runtime layer -------------------------------------------------------

$embedUrl = "https://www.python.org/ftp/python/$PythonFull/python-$PythonFull-embed-amd64.zip"
$embedZip = Join-Path $work 'embed.zip'
Write-Host "Downloading $embedUrl"
Invoke-WebRequest -Uri $embedUrl -OutFile $embedZip
Expand-Archive -LiteralPath $embedZip -DestinationPath $runtime -Force

# D5: a stray python3XX._pth would override module_search_paths outright.
# D3: no python.exe — the launcher is the multiprocessing spawn re-entry point.
function Get-BannedRuntimeFile {
    Get-ChildItem -LiteralPath $runtime -File |
        Where-Object { $_.Name -like '*._pth' -or $_.Name -like 'python*.exe' }
}

Get-BannedRuntimeFile | ForEach-Object {
    Write-Host "removing $($_.Name)"
    Remove-Item -LiteralPath $_.FullName -Force
}
$banned = @(Get-BannedRuntimeFile)
if ($banned.Count -gt 0) {
    throw "runtime still contains: $(($banned | ForEach-Object Name) -join ', ')"
}

$sitePackages = Join-Path $runtime 'Lib\site-packages'
New-Item -ItemType Directory -Force -Path $sitePackages | Out-Null
# D10: sitecustomize owns layer ordering; deliberately no base.pth here.
Copy-Item -LiteralPath (Join-Path $fixtures 'sitecustomize.py') -Destination $sitePackages

function New-LayerZip {
    param([string]$SourceDir, [string]$Destination)

    python (Join-Path $PSScriptRoot 'mkzip.py') $SourceDir $Destination
    if ($LASTEXITCODE -ne 0) { throw "failed to build $Destination" }
}

New-LayerZip -SourceDir (Join-Path $fixtures 'base-zip') `
             -Destination (Join-Path $runtime 'base.zip')

# --- app layer -----------------------------------------------------------

Copy-Item -Path (Join-Path $fixtures 'app\*') -Destination $appDir -Recurse -Force
New-LayerZip -SourceDir (Join-Path $fixtures 'app-zip') `
             -Destination (Join-Path $appDir 'app.zip')

Copy-Item -LiteralPath (Join-Path $fixtures 'poison\poisonmod.py') -Destination $poison

# --- deployment: junction + hard links (D11) -----------------------------

$pym = Join-Path $BinDir "pym-$pyVer-amd64.exe"
$pymw = Join-Path $BinDir "pymw-$pyVer-amd64.exe"
foreach ($exe in $pym, $pymw) {
    if (-not (Test-Path -LiteralPath $exe)) { throw "missing build artifact: $exe" }
}

New-Item -ItemType Junction -Path (Join-Path $appRoot 'runtime') -Target $runtime | Out-Null
New-Item -ItemType HardLink -Path (Join-Path $appRoot 'testmod.exe') -Target $pym | Out-Null
New-Item -ItemType HardLink -Path (Join-Path $appRoot 'testmod_gui.exe') -Target $pymw | Out-Null
# Stock name, so it must refuse to run anything (D7).
Copy-Item -LiteralPath $pym -Destination (Join-Path $appRoot 'pym.exe')

Write-Host "`nAssembled deployment:"
Get-ChildItem -LiteralPath $appRoot | ForEach-Object { Write-Host "  $($_.Name)" }
Get-ChildItem -LiteralPath $appDir | ForEach-Object { Write-Host "  app\$($_.Name)" }

# Hand the assertion steps their paths.
if ($env:GITHUB_ENV) {
    "SMOKE_APP=$appRoot" >> $env:GITHUB_ENV
    "SMOKE_POISON=$poison" >> $env:GITHUB_ENV
}
