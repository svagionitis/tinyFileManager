#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
BUILD_TYPE="${BUILD_TYPE:-RelWithDebInfo}"
ENABLE_QT="${TFM_ENABLE_QT:-OFF}"
ENABLE_FFMPEG="${TFM_ENABLE_FFMPEG:-OFF}"
ENABLE_GSTREAMER="${TFM_ENABLE_GSTREAMER:-OFF}"
ENABLE_WHISPER="${TFM_ENABLE_WHISPER:-OFF}"
FETCH_WHISPER="${TFM_FETCH_WHISPER:-OFF}"
ENABLE_CURL="${TFM_ENABLE_CURL:-AUTO}"
BUILD_SCRAPER_IMGUI="${TFM_BUILD_SCRAPER_IMGUI:-ON}"
USE_VCPKG="${USE_VCPKG:-OFF}"
VCPKG_ROOT="${VCPKG_ROOT:-}"
VCPKG_FEATURES="${VCPKG_MANIFEST_FEATURES:-}"

CMAKE_ARGS=(
    -B "${BUILD_DIR}"
    -G Ninja
    "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}"
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    -DWARNINGS_AS_ERRORS=ON
    -DENABLE_HARDENING=ON
    "-DTFM_ENABLE_QT=${ENABLE_QT}"
    "-DTFM_ENABLE_FFMPEG=${ENABLE_FFMPEG}"
    "-DTFM_ENABLE_GSTREAMER=${ENABLE_GSTREAMER}"
    "-DTFM_ENABLE_WHISPER=${ENABLE_WHISPER}"
    "-DTFM_FETCH_WHISPER=${FETCH_WHISPER}"
    "-DTFM_ENABLE_CURL=${ENABLE_CURL}"
    "-DTFM_BUILD_SCRAPER_IMGUI=${BUILD_SCRAPER_IMGUI}"
    -DTFM_BUILD_TESTS=ON
)

if [[ "${USE_VCPKG}" == "ON" ]]; then
    if [[ -z "${VCPKG_ROOT}" || ! -f "${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" ]]; then
        echo "Error: USE_VCPKG=ON requires VCPKG_ROOT pointing to a valid vcpkg installation." >&2
        exit 1
    fi
    CMAKE_ARGS+=(
        "-DCMAKE_TOOLCHAIN_FILE=${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        -DVCPKG_MANIFEST_MODE=ON
    )
    if [[ -n "${VCPKG_FEATURES}" ]]; then
        CMAKE_ARGS+=("-DVCPKG_MANIFEST_FEATURES=${VCPKG_FEATURES}")
    fi
fi

cmake "${CMAKE_ARGS[@]}"
cmake --build "${BUILD_DIR}" --parallel "$(nproc)"
ctest --test-dir "${BUILD_DIR}" --output-on-failure --parallel "$(nproc)"
