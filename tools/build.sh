#!/usr/bin/env bash
# Bettet web/index.html in die Firmware ein, kompiliert und lädt optional hoch.
#   tools/build.sh                 nur kompilieren
#   tools/build.sh /dev/cu.usbmodemXXXX   kompilieren + per USB flashen
set -euo pipefail
cd "$(dirname "$0")/.."

FQBN="esp32:esp32:ws_esp32_s3_matrix"
SKETCH="firmware/led_matrix"
HTML="web/index.html"
OUT="$SKETCH/web_index.h"

if grep -q ')rawliteral"' "$HTML"; then echo "Fehler: $HTML enthält den Raw-String-Delimiter" >&2; exit 1; fi
{
  echo "// Automatisch erzeugt aus $HTML durch tools/build.sh – nicht von Hand bearbeiten."
  echo "#pragma once"
  printf 'static const char INDEX_HTML[] = R"rawliteral('
  cat "$HTML"
  echo ')rawliteral";'
} > "$OUT"

arduino-cli compile --fqbn "$FQBN" "$SKETCH"
if [[ $# -ge 1 ]]; then
  arduino-cli upload --fqbn "$FQBN" -p "$1" "$SKETCH"
fi
