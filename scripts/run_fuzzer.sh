#!/usr/bin/env bash
set -euo pipefail

# Build and run libFuzzer targets on Linux using Clang and Ninja.
# Usage:
#   ./scripts/run_fuzzer.sh --target fuzz_zip_inflate --seconds 30
#   ./scripts/run_fuzzer.sh --target fuzz_zip_inflate --seconds 15 --jobs 2 --max-len 16384
#   ./scripts/run_fuzzer.sh --target fuzz_zip_inflate --merge
#   ./scripts/run_fuzzer.sh --target fuzz_zip_inflate --seconds 10 --coverage

TARGET="all"
SECONDS_LIMIT=30
BUILD_DIR="build-fuzz"
BUILD_DIR_SET=0
CORPUS_DIR="tests/fuzzing/corpus"
WORK_CORPUS_DIR=""
DICT_DIR="tests/fuzzing/dict"
ARTIFACT_DIR=""
JOBS=1
MAX_LEN=0
MERGE=0
REPORT_COVERAGE=0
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
  --target <name|all>     Fuzz target to run (default: all)
  --seconds <n>           Max total time per target in seconds (default: 30)
  --build-dir <dir>       CMake build directory (default: build-fuzz, or build-fuzz-cov with --coverage)
  --corpus-dir <dir>      Seed corpus root directory (default: tests/fuzzing/corpus)
  --work-corpus-dir <dir> Writable working corpus dir (default: <build-dir>/corpus)
  --dict-dir <dir>        Dictionary root directory (default: tests/fuzzing/dict)
  --artifact-dir <dir>    Crash/timeout artifact directory (default: <build-dir>/artifacts)
  --jobs <n>              Parallel libFuzzer jobs/workers (default: 1)
  --max-len <bytes>       Max input length passed to libFuzzer (default: 0 = libFuzzer default)
  --merge                 Minimize work + seed corpus via -merge=1
  --coverage              Build with ENABLE_COVERAGE=ON and print llvm-cov report
  --reconfigure           Force CMake reconfigure
  --clean                 Remove build directory before configuring
  --build-only            Build targets without running them
  -h, --help              Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --target) TARGET="${2:-}"; shift 2 ;;
        --seconds) SECONDS_LIMIT="${2:-}"; shift 2 ;;
        --build-dir) BUILD_DIR="${2:-}"; BUILD_DIR_SET=1; shift 2 ;;
        --corpus-dir) CORPUS_DIR="${2:-}"; shift 2 ;;
        --work-corpus-dir) WORK_CORPUS_DIR="${2:-}"; shift 2 ;;
        --dict-dir) DICT_DIR="${2:-}"; shift 2 ;;
        --artifact-dir) ARTIFACT_DIR="${2:-}"; shift 2 ;;
        --jobs) JOBS="${2:-}"; shift 2 ;;
        --max-len) MAX_LEN="${2:-}"; shift 2 ;;
        --merge) MERGE=1; shift ;;
        --coverage) REPORT_COVERAGE=1; shift ;;
        --reconfigure) RECONFIGURE=1; shift ;;
        --clean) CLEAN=1; shift ;;
        --build-only) BUILD_ONLY=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [[ "${REPORT_COVERAGE}" -eq 1 && "${BUILD_DIR_SET}" -eq 0 ]]; then
    BUILD_DIR="build-fuzz-cov"
fi
if [[ -z "${WORK_CORPUS_DIR}" ]]; then
    WORK_CORPUS_DIR="${BUILD_DIR}/corpus"
fi
if [[ -z "${ARTIFACT_DIR}" ]]; then
    ARTIFACT_DIR="${BUILD_DIR}/artifacts"
fi

REQUIRED_TOOLS=(clang clang++ ninja cmake)
if [[ "${REPORT_COVERAGE}" -eq 1 ]]; then
    REQUIRED_TOOLS+=(llvm-profdata llvm-cov)
fi
for tool in "${REQUIRED_TOOLS[@]}"; do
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
    COV_FLAG="OFF"
    if [[ "${REPORT_COVERAGE}" -eq 1 ]]; then
        COV_FLAG="ON"
    fi
    echo "Configuring libFuzzer build in '${BUILD_DIR}' (Clang + Ninja, coverage=${COV_FLAG})..."
    cmake -B "${BUILD_DIR}" -G Ninja \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_C_COMPILER=clang \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DTFM_ENABLE_FUZZING=ON \
        -DENABLE_COVERAGE="${COV_FLAG}" \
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
PROFILE_DIR="${BUILD_DIR}/profiles"
if [[ "${REPORT_COVERAGE}" -eq 1 ]]; then
    mkdir -p "${PROFILE_DIR}"
fi

for t in "${TARGETS[@]}"; do
    exe="${FUZZ_BIN_DIR}/${t}"
    if [[ ! -x "${exe}" ]]; then
        echo "Error: expected fuzz binary not found or not executable: ${exe}" >&2
        exit 1
    fi

    short_name="${t#fuzz_}"
    work_dir="${WORK_CORPUS_DIR}/${short_name}"
    mkdir -p "${work_dir}"

    target_art_dir="${ARTIFACT_DIR}/${t}"
    mkdir -p "${target_art_dir}"
    art_prefix="${target_art_dir}/"

    seed_dir="${CORPUS_DIR}/${short_name}"
    dict_file="${DICT_DIR}/${short_name}.dict"

    if [[ "${MERGE}" -eq 1 ]]; then
        merged_dir="${WORK_CORPUS_DIR}/${short_name}-merged"
        mkdir -p "${merged_dir}"
        merge_args=("-merge=1" "${merged_dir}" "${work_dir}")
        if [[ -d "${seed_dir}" ]]; then
            merge_args+=("${seed_dir}")
        fi
        echo "=== Merging corpus for ${t} -> ${merged_dir} ==="
        "${exe}" "${merge_args[@]}"
        continue
    fi

    run_args=(
        "-max_total_time=${SECONDS_LIMIT}"
        "-print_final_stats=1"
        "-artifact_prefix=${art_prefix}"
    )
    if [[ "${JOBS}" -gt 1 ]]; then
        run_args+=("-jobs=${JOBS}" "-workers=${JOBS}")
    fi
    if [[ "${MAX_LEN}" -gt 0 ]]; then
        run_args+=("-max_len=${MAX_LEN}")
    fi
    if [[ -f "${dict_file}" ]]; then
        run_args+=("-dict=${dict_file}")
    fi
    # Pass writable work dir first so discovered SHA-1 files stay out of tests/fuzzing/corpus.
    run_args+=("${work_dir}")
    if [[ -d "${seed_dir}" ]]; then
        run_args+=("${seed_dir}")
    fi

    if [[ "${REPORT_COVERAGE}" -eq 1 ]]; then
        rm -f "${PROFILE_DIR}/${t}-"*.profraw
        export LLVM_PROFILE_FILE="${PROFILE_DIR}/${t}-%p.profraw"
    fi

    echo "=== Running ${t} (${SECONDS_LIMIT} s, jobs=${JOBS}) ==="
    "${exe}" "${run_args[@]}"

    if [[ "${REPORT_COVERAGE}" -eq 1 ]]; then
        shopt -s nullglob
        profraws=("${PROFILE_DIR}/${t}-"*.profraw)
        shopt -u nullglob
        if [[ ${#profraws[@]} -gt 0 ]]; then
            profdata="${PROFILE_DIR}/${t}.profdata"
            llvm-profdata merge -sparse "${profraws[@]}" -o "${profdata}"
            echo "=== Coverage report for ${t} ==="
            llvm-cov report "${exe}" \
                "-instr-profile=${profdata}" \
                "-ignore-filename-regex=third_party|_deps|tests"
        else
            echo "Warning: no .profraw files generated for '${t}'." >&2
        fi
    fi
done
