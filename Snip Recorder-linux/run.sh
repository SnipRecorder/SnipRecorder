#!/usr/bin/env bash
set -euo pipefail
APP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BIN="$APP_DIR/build/snip-recorder"
if [ ! -x "$BIN" ]; then
    echo "Binary not built yet. Running ./build.sh first..."
    "$APP_DIR/build.sh"
fi
exec "$BIN" "$@"
