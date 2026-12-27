# Builds Release and packs the player download: dist\BlitzTheLeagueII-<version>-win64.zip
# Contents: blitz2.exe, the SDK DLLs, README.txt and licenses\. Never any game data.
#
# The version is blitz/CMakeLists.txt project(VERSION): the exe shows it and its updater
# compares it with GitHub's latest release, so bump it there. Keep the zip name ending in
# -win64.zip: the updater looks for it.
#
# Usage: powershell -ExecutionPolicy Bypass -File tools\make_release.ps1 [-Version 1.1.0] [-NoBuild]
param(
  [string]$Version,
  [switch]$NoBuild
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$cmakeVersion = [regex]::Match((Get-Content (Join-Path $root "blitz\CMakeLists.txt") -Raw),
  'project\(\w+ VERSION ([0-9.]+)').Groups[1].Value
if (-not $cmakeVersion) { throw "no project(... VERSION x.y.z) in blitz\CMakeLists.txt" }
if (-not $Version) { $Version = $cmakeVersion }
if ($Version -ne $cmakeVersion) { throw "-Version $Version differs from CMakeLists.txt's ${cmakeVersion}: bump it there" }
$bin = Join-Path $root "blitz\out\build\win-amd64\Release"
$name = "BlitzTheLeagueII-$Version-win64"
$dist = Join-Path $root "dist"
$stage = Join-Path $dist $name
$zip = Join-Path $dist "$name.zip"

if (-not $NoBuild) {
  Push-Location $PSScriptRoot
  try {
    cmd /c ".\build_blitz.bat release"
    if ($LASTEXITCODE -ne 0) { throw "build failed" }
  } finally { Pop-Location }
}

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
if (Test-Path $zip) { Remove-Item -Force $zip }
New-Item -ItemType Directory -Force $stage | Out-Null

Copy-Item (Join-Path $bin "blitz2.exe") $stage
Get-ChildItem $bin -Filter *.dll | Copy-Item -Destination $stage
Copy-Item (Join-Path $root "release\README.txt") $stage
# RecompLauncher reads this next to the exe (Easy Setup, settings): docs/ADD-SUPPORT.md upstream
Copy-Item (Join-Path $root "recomplauncher.json") $stage

# Licenses: this project, plus one text per third-party component built into the
# binaries, kept in licenses\ (THIRD_PARTY_NOTICES.md lists them). After moving the
# SDK to another version, check that folder against what the build links.
$lic = Join-Path $stage "licenses"
New-Item -ItemType Directory -Force $lic | Out-Null
Copy-Item (Join-Path $root "licenses\*.txt") $lic
Copy-Item (Join-Path $root "LICENSE") (Join-Path $lic "blitz-recomp.txt")
Copy-Item (Join-Path $root "THIRD_PARTY_NOTICES.md") $lic
$missing = [regex]::Matches((Get-Content (Join-Path $root "THIRD_PARTY_NOTICES.md") -Raw), '`([a-z0-9._-]+\.txt)`') |
  ForEach-Object { $_.Groups[1].Value } | Where-Object { -not (Test-Path (Join-Path $lic $_)) }
if ($missing) { throw "licence texts named in THIRD_PARTY_NOTICES.md but not packed: $($missing -join ', ')" }

# Guard: nothing from the game may end up in the download.
$bad = Get-ChildItem $stage -Recurse -File |
  Where-Object { $_.Extension -in '.xex', '.iso', '.mpk', '.of', '.obf', '.lf', '.sfd' -or $_.Name -eq 'blitz2.toml' }
if ($bad) { throw "game or user files in the release: $($bad.FullName -join ', ')" }

Compress-Archive -Path $stage -DestinationPath $zip
$size = [math]::Round((Get-Item $zip).Length / 1MB, 1)
"Release: $zip ($size MB)"
