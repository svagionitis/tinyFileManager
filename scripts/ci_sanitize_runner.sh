#!/usr/bin/env bash
set -euo pipefail

MODE="${1:-all}"
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

run_suite() {
    local name="$1"
    local build_dir="${REPO_ROOT}/build-${name}"
    shift

    echo "=== Running ${name} sanitizer suite ==="
    cmake -B "${build_dir}" -G Ninja \
        -DCMAKE_C_COMPILER=clang \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DWARNINGS_AS_ERRORS=ON \
        -DTFM_ENABLE_QT=OFF \
        -DTFM_BUILD_TESTS=ON \
        "$@"

    cmake --build "${build_dir}" --parallel "$(nproc)"

    case "${name}" in
        asan)
            ASAN_OPTIONS="detect_leaks=1:check_initialization_order=1:strict_init_order=1:detect_stack_use_after_return=1:halt_on_error=1" \
            LSAN_OPTIONS="suppressions=${REPO_ROOT}/sanitizers/lsan.supp" \
            ctest --test-dir "${build_dir}" --output-on-failure -j4
            ;;
        ubsan)
            UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1:suppressions=${REPO_ROOT}/sanitizers/ubsan.supp" \
            ctest --test-dir "${build_dir}" --output-on-failure -j4
            ;;
        tsan)
            TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1:suppressions=${REPO_ROOT}/sanitizers/tsan.supp" \
            ctest --test-dir "${build_dir}" --output-on-failure -j4
            ;;
    esac
}

case "${MODE}" in
    asan)  run_suite asan  -DENABLE_ASAN=ON ;;
    ubsan) run_suite ubsan -DENABLE_UBSAN=ON ;;
    tsan)  run_suite tsan  -DENABLE_TSAN=ON ;;
    all)
        run_suite asan  -DENABLE_ASAN=ON
        run_suite ubsan -DENABLE_UBSAN=ON
        run_suite tsan  -DENABLE_TSAN=ON
        ;;
    *)
        echo "Usage: $0 [asan|ubsan|tsan|all]" >&2
        exit 2
        ;;
esac
