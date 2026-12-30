#!/usr/bin/env bash
set -euo pipefail

# Build and run libFuzzer targets on Linux using Clang and Ninja.
# Usage:
#   ./scripts/run_fuzzer.sh --target fuzz_zip_inflate --seconds 30
#   ./scripts/run_fuzzer.sh --target all --seconds 15
#   ./scripts/run_fuzzer.sh --build-only --reconfigure

TARGET="all"
SECONDS_LIMIT=30
BUILD_DIR="build-fuzz"
CORPUS_DIR="tests/fuzzing/corpus"
DICT_DIR="tests/fuzzing/dict"
RECONFIGURE=0
CLEAN=0
BUILD_ONLY=0

ALL_TARGETS=(
    fuzz_nfo_parser
    fuzz_xml_lite
    fuzz_mqtt_codec
    fuzz_scraper_json
    fuzz_sevenz_decode
    fuzz_zip_inflate
    fuzz_renamer_template
    fuzz_peer_frame
    fuzz_media_probe
    fuzz_subtitle_archive
    fuzz_subtitle_codec
    fuzz_sync_state_db
    fuzz_rename_journal
    fuzz_http_utils
)

usage() {
    cat <<EOF
Usage: $0 [options]
  --target <name|all>   Fuzz target to run (default: all)
  --seconds <n>         Max total time per target in seconds (default: 30)
  --build-dir <dir>     CMake build directory (default: build-fuzz)
  --corpus-dir <dir>    Seed corpus root directory (default: tests/fuzzing/corpus)
  --dict-dir <dir>      Dictionary root directory (default: tests/fuzzing/dict)
  --reconfigure         Force CMake reconfigure
  --clean               Remove build directory before configuring
  --build-only          Build targets without running them
  -h, --help            Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --target)
            TARGET="${2:-}"
            shift 2
            ;;
        --seconds)
            SECONDS_LIMIT="${2:-}"
            shift 2
            ;;
        --build-dir)
            BUILD_DIR="${2:-}"
            shift 2
            ;;
        --corpus-dir)
            CORPUS_DIR="${2:-}"
            shift 2
            ;;
        --dict-dir)
            DICT_DIR="${2:-}"
            shift 2
            ;;
        --reconfigure)
            RECONFIGURE=1
            shift
            ;;
        --clean)
            CLEAN=1
            shift
            ;;
        --build-only)
            BUILD_ONLY=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

for tool in clang clang++ ninja cmake; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        echo "Error: required tool '${tool}' not found on PATH." >&2
        exit 1
    fi
done

if [[ "${TARGET}" == "all" ]]; then
    TARGETS=("${ALL_TARGETS[@]}")
else
    VALID=0
    for cand in "${ALL_TARGETS[@]}"; do
        if [[ "${cand}" == "${TARGET}" ]]; then
            VALID=1
            break
        fi
    done
    if [[ "${VALID}" -eq 0 ]]; then
        echo "Error: unknown target '${TARGET}'." >&2
        usage >&2
        exit 1
    fi
    TARGETS=("${TARGET}")
fi

if [[ "${CLEAN}" -eq 1 && -d "${BUILD_DIR}" ]]; then
    rm -rf "${BUILD_DIR}"
fi

if [[ "${RECONFIGURE}" -eq 1 || ! -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
    echo "Configuring libFuzzer build in '${BUILD_DIR}' (Clang + Ninja)..."
    cmake -B "${BUILD_DIR}" -G Ninja \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_C_COMPILER=clang \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DTFM_ENABLE_FUZZING=ON \
        -DTFM_BUILD_TESTS=ON \
        -DTFM_ENABLE_QT=OFF \
        -DTFM_ENABLE_FFMPEG=OFF \
        -DTFM_ENABLE_GSTREAMER=OFF \
        -DTFM_ENABLE_WHISPER=OFF \
        -DTFM_BUILD_SCRAPER_IMGUI=OFF \
        -DTFM_ENABLE_CURL=OFF
fi

echo "Building fuzz target(s): ${TARGETS[*]}"
cmake --build "${BUILD_DIR}" --parallel --target "${TARGETS[@]}"

if [[ "${BUILD_ONLY}" -eq 1 ]]; then
    exit 0
fi

FUZZ_BIN_DIR="${BUILD_DIR}/tests/fuzzing"
for t in "${TARGETS[@]}"; do
    exe="${FUZZ_BIN_DIR}/${t}"
    if [[ ! -x "${exe}" ]]; then
        echo "Error: expected fuzz binary not found or not executable: ${exe}" >&2
        exit 1
    fi

    short_name="${t#fuzz_}"
    run_args=("-max_total_time=${SECONDS_LIMIT}" "-print_final_stats=1")
    dict_file="${DICT_DIR}/${short_name}.dict"
    if [[ -f "${dict_file}" ]]; then
        run_args+=("-dict=${dict_file}")
    fi
    seed_dir="${CORPUS_DIR}/${short_name}"
    if [[ -d "${seed_dir}" ]]; then
        run_args+=("${seed_dir}")
    fi

    echo "=== Running ${t} (${SECONDS_LIMIT} s) ==="
    "${exe}" "${run_args[@]}"
done
