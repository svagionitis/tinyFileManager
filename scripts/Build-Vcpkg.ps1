<#
.SYNOPSIS
    Configure, build, and optionally test tinyFileManager using vcpkg manifest mode (vcpkg.json).

.EXAMPLE
    .\scripts\Build-Vcpkg.ps1 -EnableSqlite3 -EnableSdl2 -RunTests
    .\scripts\Build-Vcpkg.ps1 -AllFeatures -Config Release
    .\scripts\Build-Vcpkg.ps1 -VcpkgRoot C:\vcpkg -Features sqlite3,ffmpeg -Target TestScraperCore
#>
param(
    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "RelWithDebInfo",
    [string]$BuildDir = "build-vcpkg",
    [string]$Triplet = "x64-windows",
    [string]$VcpkgRoot = "",
    [string]$Qt6Dir = "",
    [string[]]$Features = @(),
    [string]$Target = "",
    [switch]$Clean,
    [switch]$Reconfigure,
    [switch]$RunTests,
    [switch]$InstallDeps,
    [switch]$EnableQt,
    [switch]$EnableSqlite3,
    [switch]$EnableFfmpeg,
    [switch]$EnableGStreamer,
    [switch]$EnableWhisper,
    [switch]$EnableSdl2,
    [switch]$EnableCurl,
    [switch]$AllFeatures
)

$ErrorActionPreference = "Stop"

# Resolve vcpkg root from parameter, VCPKG_ROOT env var, or common install locations.
$candidates = @()
if ($VcpkgRoot -ne "") { $candidates += $VcpkgRoot }
if ($env:VCPKG_ROOT) { $candidates += $env:VCPKG_ROOT }
$candidates += @("C:\vcpkg", (Join-Path $env:USERPROFILE "vcpkg"), "C:\tools\vcpkg")

$resolvedVcpkg = $null
foreach ($cand in $candidates) {
    if ($cand -and (Test-Path (Join-Path $cand "scripts\buildsystems\vcpkg.cmake"))) {
        $resolvedVcpkg = $cand
        break
    }
}

if (-not $resolvedVcpkg) {
    Write-Error "Could not locate vcpkg.cmake. Set VCPKG_ROOT or pass -VcpkgRoot <path>."
    exit 1
}

$toolchain = Join-Path $resolvedVcpkg "scripts\buildsystems\vcpkg.cmake"

# Collect manifest features matching vcpkg.json (deduplicated, preserving order).
$featureList = [System.Collections.Generic.List[string]]::new()
function Add-Feature([string]$name) {
    $trimmed = $name.Trim().ToLowerInvariant()
    if ($trimmed -ne "" -and -not $featureList.Contains($trimmed)) {
        $featureList.Add($trimmed)
    }
}

foreach ($f in $Features) {
    foreach ($part in ($f -split ",")) {
        Add-Feature $part
    }
}

if ($AllFeatures) {
    $EnableQt = $true
    $EnableSqlite3 = $true
    $EnableFfmpeg = $true
    $EnableGStreamer = $true
    $EnableWhisper = $true
    $EnableSdl2 = $true
    $EnableCurl = $true
}

if ($EnableSqlite3) { Add-Feature "sqlite3" }
if ($EnableFfmpeg) { Add-Feature "ffmpeg" }
if ($EnableGStreamer) { Add-Feature "gstreamer" }
if ($EnableWhisper) { Add-Feature "whisper" }
if ($EnableSdl2) { Add-Feature "sdl2" }
if ($EnableCurl) { Add-Feature "curl" }

if ($InstallDeps) {
    $installScript = Join-Path $PSScriptRoot "Install-Deps.ps1"
    $depParams = @{ VcpkgRoot = $resolvedVcpkg }
    if ($EnableSqlite3)   { $depParams.Sqlite = $true }
    if ($EnableFfmpeg)    { $depParams.Ffmpeg = $true }
    if ($EnableGStreamer) { $depParams.GStreamer = $true }
    if ($EnableWhisper)   { $depParams.Whisper = $true }
    if ($EnableSdl2)      { $depParams.Sdl2 = $true }
    if ($EnableCurl)      { $depParams.Curl = $true }
    & $installScript @depParams
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}

if ($Reconfigure -or -not (Test-Path (Join-Path $BuildDir "CMakeCache.txt"))) {
    $qtFlag = if ($EnableQt) { "ON" } else { "OFF" }
    $ffFlag = if ($EnableFfmpeg) { "ON" } else { "OFF" }
    $gstFlag = if ($EnableGStreamer) { "ON" } else { "OFF" }
    $whFlag = if ($EnableWhisper) { "ON" } else { "OFF" }
    $curlFlag = if ($EnableCurl) { "ON" } else { "AUTO" }
    $featuresArg = ($featureList -join ";")

    $cmakeArgs = @(
        "-B", $BuildDir,
        "-G", "Visual Studio 17 2022",
        "-A", "x64",
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
        "-DVCPKG_TARGET_TRIPLET=$Triplet",
        "-DVCPKG_MANIFEST_MODE=ON",
        "-DWARNINGS_AS_ERRORS=ON",
        "-DENABLE_HARDENING=ON",
        "-DTFM_ENABLE_QT=$qtFlag",
        "-DTFM_ENABLE_FFMPEG=$ffFlag",
        "-DTFM_ENABLE_GSTREAMER=$gstFlag",
        "-DTFM_ENABLE_WHISPER=$whFlag",
        "-DTFM_ENABLE_CURL=$curlFlag",
        "-DTFM_BUILD_SCRAPER_IMGUI=ON",
        "-DTFM_BUILD_TESTS=ON"
    )
    if ($featuresArg -ne "") {
        $cmakeArgs += "-DVCPKG_MANIFEST_FEATURES=$featuresArg"
    }

    if ($EnableQt) {
        $resolvedQt6 = $null
        $qtCandidates = @()
        if ($Qt6Dir -ne "") { $qtCandidates += $Qt6Dir }
        if ($env:Qt6_DIR) { $qtCandidates += $env:Qt6_DIR }
        if ($env:CMAKE_PREFIX_PATH) {
            foreach ($p in ($env:CMAKE_PREFIX_PATH -split ";")) {
                if ($p -ne "") { $qtCandidates += (Join-Path $p "lib\cmake\Qt6") }
            }
        }
        $qtDirs = Get-ChildItem "C:\Qt\*\msvc*_64\lib\cmake\Qt6" -Directory -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending
        foreach ($d in $qtDirs) { $qtCandidates += $d.FullName }

        foreach ($cand in $qtCandidates) {
            if ($cand -and (Test-Path (Join-Path $cand "Qt6Config.cmake"))) {
                $resolvedQt6 = $cand
                break
            }
        }
        if ($resolvedQt6) {
            $cmakeArgs += "-DQt6_DIR=$resolvedQt6"
            Write-Host "Using Qt6_DIR: $resolvedQt6"
        } else {
            Write-Warning "Qt6Config.cmake not found; pass -Qt6Dir <path>\lib\cmake\Qt6 or set Qt6_DIR/CMAKE_PREFIX_PATH."
        }
    }

    Write-Host "Using vcpkg toolchain: $toolchain"
    Write-Host "Triplet: $Triplet | Features: $(if ($featuresArg -ne '') { $featuresArg } else { '<default (gtest)>' })"
    cmake @cmakeArgs
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$buildArgs = @("--build", $BuildDir, "--config", $Config, "--parallel")
if ($Target -ne "") {
    $buildArgs += @("--target", $Target)
}
cmake @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($RunTests) {
    $vcpkgBinDir = Join-Path $BuildDir "vcpkg_installed\$Triplet\bin"
    if (Test-Path $vcpkgBinDir) {
        $resolvedBin = (Resolve-Path $vcpkgBinDir).Path
        $env:PATH = "$resolvedBin;$env:PATH"
    }
    $gstPluginDir = Join-Path $BuildDir "vcpkg_installed\$Triplet\plugins\gstreamer"
    if (-not $env:GST_PLUGIN_PATH -and (Test-Path $gstPluginDir)) {
        $env:GST_PLUGIN_PATH = (Resolve-Path $gstPluginDir).Path
    }
    ctest --test-dir $BuildDir -C $Config --output-on-failure --parallel
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
