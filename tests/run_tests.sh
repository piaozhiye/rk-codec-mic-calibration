#!/bin/sh
set -e
TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
KIT_DIR="$(cd "${TEST_DIR}/.." && pwd)"
"${KIT_DIR}/tools/build_analyzer.sh"
gcc -std=c99 -O2 -Wall -Wextra -o "${TEST_DIR}/test_pcm_analyze" "${TEST_DIR}/test_pcm_analyze.c" -lm
"${TEST_DIR}/test_pcm_analyze" "${KIT_DIR}/tools/pcm_analyze" | tee "${TEST_DIR}/unit_test_report.txt"
rm -f /tmp/ut_*.wav "${TEST_DIR}/test_pcm_analyze"
