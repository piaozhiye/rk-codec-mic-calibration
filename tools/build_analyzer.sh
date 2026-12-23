#!/bin/sh
set -e
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
gcc -std=c99 -O2 -Wall -Wextra -o "${SCRIPT_DIR}/pcm_analyze" "${SCRIPT_DIR}/pcm_analyze.c" -lm
echo "Built: ${SCRIPT_DIR}/pcm_analyze"
