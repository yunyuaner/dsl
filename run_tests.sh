#!/usr/bin/env bash
# Thin wrapper to invoke the Python test runner (portable on MSYS2)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
exec python3 "$SCRIPT_DIR/run_tests.py" "$@"
