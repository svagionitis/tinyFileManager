param(
    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "RelWithDebInfo",
    [string]$Target = "",
    [switch]$Clean,
    [switch]$Reconfigure,
    [switch]$RunTests,
    [switch]$EnableQt,
    [switch]$EnableFfmpeg,
    [switch]$EnableGStreamer,
    [switch]$EnableWhisper,
    [switch]$FetchWhisper
)

$ErrorActionPreference = "Stop"
$BuildDir = "build"

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}

if ($Reconfigure -or -not (Test-Path (Join-Path $BuildDir "CMakeCache.txt"))) {
    $qtFlag = if ($EnableQt) { "ON" } else { "OFF" }
    $ffFlag = if ($EnableFfmpeg) { "ON" } else { "OFF" }
    $gstFlag = if ($EnableGStreamer) { "ON" } else { "OFF" }
    $whFlag = if ($EnableWhisper) { "ON" } else { "OFF" }
    $fwFlag = if ($FetchWhisper) { "ON" } else { "OFF" }
    $cmakeArgs = @(
        "-B", $BuildDir,
        "-G", "Visual Studio 17 2022",
        "-A", "x64",
        "-DWARNINGS_AS_ERRORS=ON",
        "-DENABLE_HARDENING=ON",
        "-DTFM_ENABLE_QT=$qtFlag",
        "-DTFM_ENABLE_FFMPEG=$ffFlag",
        "-DTFM_ENABLE_GSTREAMER=$gstFlag",
        "-DTFM_ENABLE_WHISPER=$whFlag",
        "-DTFM_FETCH_WHISPER=$fwFlag",
        "-DTFM_BUILD_TESTS=ON"
    )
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
    ctest --test-dir $BuildDir -C $Config --output-on-failure --parallel
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
