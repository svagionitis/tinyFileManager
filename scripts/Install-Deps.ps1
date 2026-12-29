<#
.SYNOPSIS
    Provision optional FFmpeg, GStreamer, Whisper, and SQLite3 dependencies on Windows.
#>
[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [switch]$All,
    [switch]$Sqlite,
    [switch]$Ffmpeg,
    [switch]$GStreamer,
    [switch]$Whisper,
    [switch]$Sdl2,
    [switch]$Curl,
    [switch]$CliTools,
    [ValidateSet("none", "tiny", "base", "small")]
    [string]$Model = "none",
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$Prefix = (Join-Path $env:LOCALAPPDATA "tinyFileManager\deps")
)

$ErrorActionPreference = "Stop"

if ($All) {
    $Sqlite = $true
    $Ffmpeg = $true
    $GStreamer = $true
    $Whisper = $true
    $Sdl2 = $true
    $Curl = $true
    $CliTools = $true
}

$vcpkgFeatures = @()
if ($Sqlite)    { $vcpkgFeatures += "sqlite3" }
if ($Ffmpeg)    { $vcpkgFeatures += "ffmpeg" }
if ($GStreamer) { $vcpkgFeatures += "gstreamer" }
if ($Whisper)   { $vcpkgFeatures += "whisper" }
if ($Sdl2)      { $vcpkgFeatures += "sdl2" }
if ($Curl)      { $vcpkgFeatures += "curl" }

if ($vcpkgFeatures.Count -gt 0 -and -not [string]::IsNullOrWhiteSpace($VcpkgRoot)) {
    $vcpkgExe = Join-Path $VcpkgRoot "vcpkg.exe"
    if (Test-Path $vcpkgExe) {
        $featureArgs = $vcpkgFeatures | ForEach-Object { "--x-feature=$_" }
        if ($PSCmdlet.ShouldProcess("vcpkg", "Install features: $($vcpkgFeatures -join ', ')")) {
            & $vcpkgExe install --triplet x64-windows @featureArgs
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
    } else {
        Write-Warning "vcpkg.exe not found under '$VcpkgRoot'; skipping vcpkg manifest install."
    }
} elseif ($vcpkgFeatures.Count -gt 0) {
    Write-Host "Tip: Set VCPKG_ROOT to auto-install C-API libraries via vcpkg features ($($vcpkgFeatures -join ';'))."
    Write-Host "     Or for Whisper C-API, pass -DTFM_ENABLE_WHISPER=ON -DTFM_FETCH_WHISPER=ON directly to CMake."
}

if ($CliTools -or $Ffmpeg) {
    if (Get-Command winget -ErrorAction SilentlyContinue) {
        if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
            if ($PSCmdlet.ShouldProcess("winget", "Install Gyan.FFmpeg")) {
                winget install -e --id Gyan.FFmpeg --accept-package-agreements --accept-source-agreements
            }
        } else {
            Write-Host "ffmpeg CLI already installed on PATH."
        }
    } else {
        Write-Warning "winget not found; install ffmpeg manually and add to PATH."
    }
}

if ($GStreamer) {
    if ([string]::IsNullOrWhiteSpace($env:GSTREAMER_1_0_ROOT_MSVC_X86_64)) {
        Write-Host "GStreamer MSVC SDK not detected (GSTREAMER_1_0_ROOT_MSVC_X86_64 unset)."
        Write-Host "Install official MSVC x86_64 runtime+devel MSI from https://gstreamer.freedesktop.org/download/ or use vcpkg feature 'gstreamer'."
    } else {
        Write-Host "Detected GStreamer SDK: $env:GSTREAMER_1_0_ROOT_MSVC_X86_64"
    }
}

if ($Whisper -and [string]::IsNullOrWhiteSpace($VcpkgRoot)) {
    $whisperTag = "v1.7.5"
    $tmpDir = Join-Path ([System.IO.Path]::GetTempPath()) "tfm_whisper_build"
    $tarFile = Join-Path $tmpDir "whisper.tar.gz"
    $tarUrl = "https://github.com/ggml-org/whisper.cpp/archive/refs/tags/$whisperTag.tar.gz"
    if ($PSCmdlet.ShouldProcess($Prefix, "Build whisper.cpp $whisperTag from source")) {
        New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
        Invoke-WebRequest -Uri $tarUrl -OutFile $tarFile
        tar -xzf $tarFile -C $tmpDir
        $srcDir = Join-Path $tmpDir "whisper.cpp-$($whisperTag.TrimStart('v'))"
        $bldDir = Join-Path $tmpDir "build"
        cmake -S $srcDir -B $bldDir -G "Visual Studio 17 2022" -A x64 `
            "-DCMAKE_INSTALL_PREFIX=$Prefix" `
            -DBUILD_SHARED_LIBS=OFF -DWHISPER_BUILD_TESTS=OFF -DWHISPER_BUILD_EXAMPLES=ON
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        cmake --build $bldDir --config Release --parallel
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        cmake --install $bldDir --config Release
        Remove-Item -Recurse -Force $tmpDir -ErrorAction SilentlyContinue
        Write-Host "Whisper installed to $Prefix. Pass -DCMAKE_PREFIX_PATH=`"$Prefix`" -DTFM_ENABLE_WHISPER=ON."
    }
}

if ($Model -ne "none") {
    $modelDir = Join-Path $env:LOCALAPPDATA "tinyFileManager\models"
    $modelFile = "ggml-$Model.bin"
    $destPath = Join-Path $modelDir $modelFile
    $tmpPath = "$destPath.tmp"
    $url = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/$modelFile"
    if ($PSCmdlet.ShouldProcess($destPath, "Download Whisper GGML model ($Model)")) {
        New-Item -ItemType Directory -Force -Path $modelDir | Out-Null
        Invoke-WebRequest -Uri $url -OutFile $tmpPath
        Move-Item -Force $tmpPath $destPath
        $hash = (Get-FileHash -Algorithm SHA256 -Path $destPath).Hash
        Write-Host "Model ready: $destPath (SHA256: $hash)"
    }
}
