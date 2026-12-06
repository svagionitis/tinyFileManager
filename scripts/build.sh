#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build}"
BUILD_TYPE="${BUILD_TYPE:-RelWithDebInfo}"
ENABLE_QT="${TFM_ENABLE_QT:-OFF}"

cmake -B "${BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DWARNINGS_AS_ERRORS=ON \
    -DENABLE_HARDENING=ON \
    -DTFM_ENABLE_QT="${ENABLE_QT}" \
    -DTFM_BUILD_TESTS=ON

cmake --build "${BUILD_DIR}" --parallel "$(nproc)"
ctest --test-dir "${BUILD_DIR}" --output-on-failure --parallel "$(nproc)"
