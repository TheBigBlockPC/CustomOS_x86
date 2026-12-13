#!/usr/bin/env bash
set -euo pipefail

exec python3 "$(dirname -- "$0")/src/debug/serial_console.py" "$@"
