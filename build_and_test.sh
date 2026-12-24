#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${ROOT_DIR}/build"
BUILD_TYPE="Release"
CLEAN=0
RUN_TESTS=1
TEST_REGEX=""

usage() {
    cat <<EOF
Usage: ./build_and_test.sh [options]

Options:
  --clean          Remove build/ before configuring
  --debug          Build in Debug mode (default: Release)
  --no-test        Build only, skip ctest
  --suite <name>   Run only matching CTest suite (e.g. unit_tests, e2e_tests, diagnostic_tests, llvm_ir_tests, examples_smoke)
  -h, --help       Show this help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --clean)
            CLEAN=1
            shift
            ;;
        --debug)
            BUILD_TYPE="Debug"
            shift
            ;;
        --no-test)
            RUN_TESTS=0
            shift
            ;;
        --suite)
            if [[ $# -lt 2 ]]; then
                echo "error: missing suite name after --suite" >&2
                exit 1
            fi
            TEST_REGEX="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "error: unknown option '$1'" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [[ "${CLEAN}" -eq 1 ]]; then
    echo "==> Cleaning ${BUILD_DIR}"
    rm -rf "${BUILD_DIR}"
fi

GENERATOR="Unix Makefiles"
if command -v ninja >/dev/null 2>&1; then
    GENERATOR="Ninja"
fi

echo "==> Configuring (${BUILD_TYPE}, ${GENERATOR})"
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -G "${GENERATOR}" -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"

echo "==> Building krustc and tests"
cmake --build "${BUILD_DIR}" -j

if [[ "${RUN_TESTS}" -eq 1 ]]; then
    echo "==> Running tests"
    if [[ -n "${TEST_REGEX}" ]]; then
        ctest --test-dir "${BUILD_DIR}" -R "${TEST_REGEX}" --output-on-failure --verbose
    else
        ctest --test-dir "${BUILD_DIR}" --output-on-failure
    fi
fi

echo "==> Done! Compiler binary: ${BUILD_DIR}/krustc"
