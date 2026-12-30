<#
.SYNOPSIS
    Build and run libFuzzer targets on Windows using LLVM Clang and Ninja.

.EXAMPLE
    .\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 30
    .\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 15 -Jobs 2 -MaxLen 16384
    .\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Merge
    .\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 10 -ReportCoverage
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
    [string]$WorkCorpusDir = "",
    [string]$DictDir = "tests\fuzzing\dict",
    [string]$ArtifactDir = "",
    [int]$Jobs = 1,
    [int]$MaxLen = 0,
    [switch]$Merge,
    [switch]$ReportCoverage,
    [switch]$Reconfigure,
    [switch]$Clean,
    [switch]$BuildOnly
)

$ErrorActionPreference = "Stop"

if ($ReportCoverage -and -not $PSBoundParameters.ContainsKey("BuildDir")) {
    $BuildDir = "build-fuzz-cov"
}
if ($WorkCorpusDir -eq "") {
    $WorkCorpusDir = Join-Path $BuildDir "corpus"
}
if ($ArtifactDir -eq "") {
    $ArtifactDir = Join-Path $BuildDir "artifacts"
}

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

$requiredTools = @("clang", "clang++", "ninja", "cmake")
if ($ReportCoverage) {
    $requiredTools += @("llvm-profdata", "llvm-cov")
}
foreach ($tool in $requiredTools) {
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
    $covFlag = if ($ReportCoverage) { "ON" } else { "OFF" }
    $cmakeArgs = @(
        "-B", $BuildDir,
        "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
        "-DCMAKE_C_COMPILER=clang",
        "-DCMAKE_CXX_COMPILER=clang++",
        "-DTFM_ENABLE_FUZZING=ON",
        "-DENABLE_COVERAGE=$covFlag",
        "-DTFM_BUILD_TESTS=ON",
        "-DTFM_ENABLE_QT=OFF",
        "-DTFM_ENABLE_FFMPEG=OFF",
        "-DTFM_ENABLE_GSTREAMER=OFF",
        "-DTFM_ENABLE_WHISPER=OFF",
        "-DTFM_BUILD_SCRAPER_IMGUI=OFF",
        "-DTFM_ENABLE_CURL=OFF"
    )
    Write-Host "Configuring libFuzzer build in '$BuildDir' (Clang + Ninja, coverage=$covFlag)..."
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
$profileDir = Join-Path $BuildDir "profiles"
if ($ReportCoverage) {
    New-Item -ItemType Directory -Force -Path $profileDir | Out-Null
}

foreach ($t in $targets) {
    $exe = Join-Path $fuzzBinDir "$t.exe"
    if (-not (Test-Path $exe)) {
        Write-Error "Expected fuzz binary not found: $exe"
        exit 1
    }

    $shortName = $t -replace "^fuzz_", ""
    $workDir = Join-Path $WorkCorpusDir $shortName
    New-Item -ItemType Directory -Force -Path $workDir | Out-Null

    $targetArtDir = Join-Path $ArtifactDir $t
    New-Item -ItemType Directory -Force -Path $targetArtDir | Out-Null
    $artPrefix = "$targetArtDir\"

    $seedDir = Join-Path $CorpusDir $shortName
    $dictFile = Join-Path $DictDir "$shortName.dict"

    if ($Merge) {
        $mergedDir = Join-Path $WorkCorpusDir "$shortName-merged"
        New-Item -ItemType Directory -Force -Path $mergedDir | Out-Null
        $mergeArgs = @("-merge=1", $mergedDir, $workDir)
        if (Test-Path $seedDir) {
            $mergeArgs += $seedDir
        }
        Write-Host "=== Merging corpus for $t -> $mergedDir ==="
        & $exe @mergeArgs
        if ($LASTEXITCODE -ne 0) {
            Write-Error "Corpus merge for '$t' exited with code $LASTEXITCODE."
            exit $LASTEXITCODE
        }
        continue
    }

    $runArgs = @(
        "-max_total_time=$Seconds",
        "-print_final_stats=1",
        "-artifact_prefix=$artPrefix"
    )
    if ($Jobs -gt 1) {
        $runArgs += @("-jobs=$Jobs", "-workers=$Jobs")
    }
    if ($MaxLen -gt 0) {
        $runArgs += "-max_len=$MaxLen"
    }
    if (Test-Path $dictFile) {
        $runArgs += "-dict=$dictFile"
    }
    # Pass writable work dir first so discovered SHA-1 files stay out of tests\fuzzing\corpus.
    $runArgs += $workDir
    if (Test-Path $seedDir) {
        $runArgs += $seedDir
    }

    if ($ReportCoverage) {
        Get-ChildItem $profileDir -Filter "$t-*.profraw" -ErrorAction SilentlyContinue | Remove-Item -Force
        $env:LLVM_PROFILE_FILE = Join-Path $profileDir "$t-%p.profraw"
    }

    Write-Host "=== Running $t ($Seconds s, jobs=$Jobs) ==="
    & $exe @runArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Fuzzer '$t' exited with code $LASTEXITCODE."
        exit $LASTEXITCODE
    }

    if ($ReportCoverage) {
        $profraws = @(Get-ChildItem $profileDir -Filter "$t-*.profraw" -ErrorAction SilentlyContinue |
            Select-Object -ExpandProperty FullName)
        if ($profraws.Count -gt 0) {
            $profdata = Join-Path $profileDir "$t.profdata"
            $profArgs = @("merge", "-sparse") + $profraws + @("-o", $profdata)
            & llvm-profdata @profArgs
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            Write-Host "=== Coverage report for $t ==="
            & llvm-cov report $exe "-instr-profile=$profdata" "-ignore-filename-regex=third_party|_deps|tests"
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        } else {
            Write-Warning "No .profraw files generated for '$t'."
        }
    }
}
