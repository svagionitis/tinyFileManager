<#
.SYNOPSIS
    Build and run libFuzzer targets on Windows using LLVM Clang and Ninja.

.EXAMPLE
    .\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 30
    .\scripts\Run-Fuzzer.ps1 -Target all -Seconds 15
    .\scripts\Run-Fuzzer.ps1 -BuildOnly -Reconfigure
#>
param(
    [ValidateSet(
        "all",
        "fuzz_nfo_parser",
        "fuzz_xml_lite",
        "fuzz_mqtt_codec",
        "fuzz_scraper_json",
        "fuzz_sevenz_decode",
        "fuzz_zip_inflate",
        "fuzz_renamer_template",
        "fuzz_peer_frame",
        "fuzz_media_probe",
        "fuzz_subtitle_archive",
        "fuzz_subtitle_codec",
        "fuzz_sync_state_db",
        "fuzz_rename_journal",
        "fuzz_http_utils"
    )]
    [string]$Target = "all",
    [int]$Seconds = 30,
    [string]$BuildDir = "build-fuzz",
    [string]$CorpusDir = "tests\fuzzing\corpus",
    [string]$DictDir = "tests\fuzzing\dict",
    [switch]$Reconfigure,
    [switch]$Clean,
    [switch]$BuildOnly
)

$ErrorActionPreference = "Stop"

$allTargets = @(
    "fuzz_nfo_parser",
    "fuzz_xml_lite",
    "fuzz_mqtt_codec",
    "fuzz_scraper_json",
    "fuzz_sevenz_decode",
    "fuzz_zip_inflate",
    "fuzz_renamer_template",
    "fuzz_peer_frame",
    "fuzz_media_probe",
    "fuzz_subtitle_archive",
    "fuzz_subtitle_codec",
    "fuzz_sync_state_db",
    "fuzz_rename_journal",
    "fuzz_http_utils"
)

foreach ($tool in @("clang", "clang++", "ninja", "cmake")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        Write-Error "Required tool '$tool' not found on PATH."
        exit 1
    }
}

$targets = if ($Target -eq "all") { $allTargets } else { @($Target) }

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}

if ($Reconfigure -or -not (Test-Path (Join-Path $BuildDir "CMakeCache.txt"))) {
    $cmakeArgs = @(
        "-B", $BuildDir,
        "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
        "-DCMAKE_C_COMPILER=clang",
        "-DCMAKE_CXX_COMPILER=clang++",
        "-DTFM_ENABLE_FUZZING=ON",
        "-DTFM_BUILD_TESTS=ON",
        "-DTFM_ENABLE_QT=OFF",
        "-DTFM_ENABLE_FFMPEG=OFF",
        "-DTFM_ENABLE_GSTREAMER=OFF",
        "-DTFM_ENABLE_WHISPER=OFF",
        "-DTFM_BUILD_SCRAPER_IMGUI=OFF",
        "-DTFM_ENABLE_CURL=OFF"
    )
    Write-Host "Configuring libFuzzer build in '$BuildDir' (Clang + Ninja)..."
    cmake @cmakeArgs
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "Building fuzz target(s): $($targets -join ', ')"
$buildArgs = @("--build", $BuildDir, "--parallel", "--target") + $targets
cmake @buildArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($BuildOnly) {
    exit 0
}

# Ensure LLVM ASan runtime DLL (clang_rt.asan_dynamic-x86_64.dll) is on PATH.
$clangResDir = (& clang --print-resource-dir).Trim()
$asanDllDir = Join-Path $clangResDir "lib\windows"
if (Test-Path $asanDllDir) {
    $env:PATH = "$asanDllDir;$env:PATH"
}

$fuzzBinDir = Join-Path $BuildDir "tests\fuzzing"
foreach ($t in $targets) {
    $exe = Join-Path $fuzzBinDir "$t.exe"
    if (-not (Test-Path $exe)) {
        Write-Error "Expected fuzz binary not found: $exe"
        exit 1
    }

    $shortName = $t -replace "^fuzz_", ""
    $runArgs = @("-max_total_time=$Seconds", "-print_final_stats=1")
    $dictFile = Join-Path $DictDir "$shortName.dict"
    if (Test-Path $dictFile) {
        $runArgs += "-dict=$dictFile"
    }
    $seedDir = Join-Path $CorpusDir $shortName
    if (Test-Path $seedDir) {
        $runArgs += $seedDir
    }

    Write-Host "=== Running $t ($Seconds s) ==="
    & $exe @runArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Fuzzer '$t' exited with code $LASTEXITCODE."
        exit $LASTEXITCODE
    }
}
