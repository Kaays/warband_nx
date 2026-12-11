#!/bin/sh
HERE="$(cd "$(dirname "$0")" && pwd)"
LAUNCHER_DIR="$HERE" PAYLOAD=warband_nx exec "$HERE/../runtime/launcher/build.sh" "$@"
