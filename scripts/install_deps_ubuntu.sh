#!/usr/bin/env bash
# ==============================================================================
# install_deps_ubuntu.sh — Provision FFmpeg, GStreamer, Whisper & SQLite3 on Ubuntu
# ==============================================================================
set -euo pipefail

DO_SQLITE=0
DO_FFMPEG=0
DO_GSTREAMER=0
DO_WHISPER=0
DO_QT=0
DO_SDL2=0
DO_CURL=0
DRY_RUN=0
MODEL_TIER=""
PREFIX="${HOME}/.local"
MODEL_DIR="${XDG_DATA_HOME:-${HOME}/.local/share}/tinyFileManager/models"
WHISPER_TAG="v1.7.5"

usage() {
    cat <<EOF
Usage: $0 [options]
  --all                 Install sqlite3, ffmpeg, gstreamer, whisper (C-API + CLI)
  --sqlite              Install libsqlite3-dev via apt
  --ffmpeg              Install ffmpeg CLI and libav*-dev via apt
  --gstreamer           Install gstreamer1.0 tools, plugins, and dev headers via apt
  --whisper             Build & install whisper.cpp (${WHISPER_TAG}) into --prefix
  --qt                  Install Qt6 base dev packages via apt
  --sdl2                Install libsdl2-dev and libstb-dev via apt (for tfm-scraper-gui)
  --curl                Install libcurl4-openssl-dev and curl via apt
  --model <tier>        Download GGML Whisper model (tiny|base|small) to ${MODEL_DIR}
  --prefix <dir>        Install prefix for source builds (default: ${PREFIX})
  --dry-run             Print planned actions without executing
  -h, --help            Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --all)       DO_SQLITE=1; DO_FFMPEG=1; DO_GSTREAMER=1; DO_WHISPER=1; DO_SDL2=1; DO_CURL=1; shift ;;
        --sqlite)    DO_SQLITE=1; shift ;;
        --ffmpeg)    DO_FFMPEG=1; shift ;;
        --gstreamer) DO_GSTREAMER=1; shift ;;
        --whisper)   DO_WHISPER=1; shift ;;
        --qt)        DO_QT=1; shift ;;
        --sdl2)      DO_SDL2=1; shift ;;
        --curl)      DO_CURL=1; shift ;;
        --dry-run)   DRY_RUN=1; shift ;;
        --model)     MODEL_TIER="${2:-}"; shift 2 ;;
        --prefix)    PREFIX="${2:-}"; shift 2 ;;
        -h|--help)   usage; exit 0 ;;
        *)           echo "Unknown option: $1" >&2; usage; exit 2 ;;
    esac
done

run_cmd() {
    if [[ "${DRY_RUN}" -eq 1 ]]; then
        echo "[dry-run] $*"
    else
        "$@"
    fi
}

APT_PKGS=()
if [[ "${DO_SQLITE}" -eq 1 ]]; then
    APT_PKGS+=(libsqlite3-dev)
fi
if [[ "${DO_FFMPEG}" -eq 1 ]]; then
    APT_PKGS+=(ffmpeg libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev pkg-config)
fi
if [[ "${DO_GSTREAMER}" -eq 1 ]]; then
    APT_PKGS+=(gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly gstreamer1.0-libav libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev pkg-config)
fi
if [[ "${DO_QT}" -eq 1 ]]; then
    APT_PKGS+=(qt6-base-dev)
fi
if [[ "${DO_SDL2}" -eq 1 ]]; then
    APT_PKGS+=(libsdl2-dev libstb-dev)
fi
if [[ "${DO_CURL}" -eq 1 ]]; then
    APT_PKGS+=(libcurl4-openssl-dev curl)
fi

if [[ ${#APT_PKGS[@]} -gt 0 ]]; then
    echo "=== Installing Ubuntu apt packages: ${APT_PKGS[*]} ==="
    run_cmd sudo apt-get update
    run_cmd sudo apt-get install -y "${APT_PKGS[@]}"
fi

if [[ "${DO_WHISPER}" -eq 1 ]]; then
    echo "=== Building whisper.cpp (${WHISPER_TAG}) into ${PREFIX} ==="
    TMP_DIR="$(mktemp -d)"
    trap 'rm -rf "${TMP_DIR}"' EXIT
    TAR_URL="https://github.com/ggml-org/whisper.cpp/archive/refs/tags/${WHISPER_TAG}.tar.gz"
    run_cmd curl -fL "${TAR_URL}" -o "${TMP_DIR}/whisper.tar.gz"
    run_cmd tar -xzf "${TMP_DIR}/whisper.tar.gz" -C "${TMP_DIR}"
    SRC_DIR="${TMP_DIR}/whisper.cpp-${WHISPER_TAG#v}"
    run_cmd cmake -S "${SRC_DIR}" -B "${TMP_DIR}/build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="${PREFIX}" \
        -DBUILD_SHARED_LIBS=OFF \
        -DWHISPER_BUILD_TESTS=OFF \
        -DWHISPER_BUILD_EXAMPLES=ON
    run_cmd cmake --build "${TMP_DIR}/build" --parallel "$(nproc)"
    run_cmd cmake --install "${TMP_DIR}/build"
    echo "Whisper installed. Configure tinyFileManager with:"
    echo "  cmake -B build -DTFM_ENABLE_WHISPER=ON -DCMAKE_PREFIX_PATH=\"${PREFIX}\""
fi

if [[ -n "${MODEL_TIER}" ]]; then
    case "${MODEL_TIER}" in
        tiny|base|small) ;;
        *) echo "Invalid --model tier (expected tiny|base|small): ${MODEL_TIER}" >&2; exit 2 ;;
    esac
    MODEL_FILE="ggml-${MODEL_TIER}.bin"
    MODEL_URL="https://huggingface.co/ggerganov/whisper.cpp/resolve/main/${MODEL_FILE}"
    echo "=== Downloading Whisper model ${MODEL_FILE} -> ${MODEL_DIR} ==="
    run_cmd mkdir -p "${MODEL_DIR}"
    run_cmd curl -fL "${MODEL_URL}" -o "${MODEL_DIR}/${MODEL_FILE}.tmp"
    run_cmd mv -f "${MODEL_DIR}/${MODEL_FILE}.tmp" "${MODEL_DIR}/${MODEL_FILE}"
    echo "Model ready: ${MODEL_DIR}/${MODEL_FILE}"
fi
