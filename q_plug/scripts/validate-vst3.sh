#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/cmake-build-debug}"
PLUGIN_NAME="${PLUGIN_NAME:-QPlug Gain}"
PLUGIN="$BUILD/products/$PLUGIN_NAME.vst3"
# clap-wrapper gives each format a folder of its own on Windows.
[ -e "$PLUGIN" ] || PLUGIN="$BUILD/products/VST3/$PLUGIN_NAME.vst3"

if [ ! -d "$PLUGIN" ]; then
    echo "ERROR: VST3 not built. Build it first; looked in $BUILD/products"
    exit 1
fi

PASS=0
FAIL=0

# A path the build's configure recorded in its CMakeCache.txt: the
# validators it downloaded, or the ones it was given.
cached() {
    sed -n "s/^$1:[A-Z]*=//p" "$BUILD/CMakeCache.txt" 2>/dev/null | head -1
}

# ------------------------------------------------------------------
# pluginval
# ------------------------------------------------------------------
PLUGINVAL_BIN=""
for candidate in \
    "${PLUGINVAL:-}" \
    "$(cached PLUGINVAL)" \
    "pluginval" \
    "/Applications/pluginval.app/Contents/MacOS/pluginval"; do
    [ -z "$candidate" ] && continue
    if command -v "$candidate" &>/dev/null || [ -x "$candidate" ]; then
        PLUGINVAL_BIN="$candidate"
        break
    fi
done

# pluginval's editor tests need a desktop to open a window on. Where there
# is none, an SSH session or a service on Windows, Q_PLUG_SKIP_GUI_TESTS runs
# everything else, and says so, so a skipped editor never passes quietly.
PLUGINVAL_ARGS=(--validate-in-process --strictness-level 10)
if [ -n "${Q_PLUG_SKIP_GUI_TESTS:-}" ]; then
    PLUGINVAL_ARGS+=(--skip-gui-tests)
    echo "NOTE: Q_PLUG_SKIP_GUI_TESTS is set; the editor is not tested"
fi

if [ -n "$PLUGINVAL_BIN" ]; then
    echo "=== pluginval (VST3) ==="
    if "$PLUGINVAL_BIN" "${PLUGINVAL_ARGS[@]}" "$PLUGIN"
    then
        PASS=$((PASS+1))
    else
        FAIL=$((FAIL+1))
    fi
else
    echo "SKIP: pluginval not found"
    echo "  brew install --cask pluginval"
    echo "  or https://github.com/Tracktion/pluginval"
fi

# ------------------------------------------------------------------
# Steinberg VST3 SDK validator
# ------------------------------------------------------------------
STEINBERG_VALIDATOR=""
for candidate in \
    "$(xcode-select -p 2>/dev/null)/../SharedFrameworks/vst3sdk/bin/validator" \
    "/usr/local/bin/vstvalidator" \
    "vstvalidator"; do
    if [ -x "$candidate" ] 2>/dev/null \
        || command -v "$candidate" &>/dev/null; then
        STEINBERG_VALIDATOR="$candidate"
        break
    fi
done

if [ -n "$STEINBERG_VALIDATOR" ]; then
    echo "=== Steinberg VST3 validator ==="
    "$STEINBERG_VALIDATOR" "$PLUGIN" && PASS=$((PASS+1)) || FAIL=$((FAIL+1))
else
    echo "SKIP: Steinberg vst3 validator not found"
fi

echo ""
echo "Results: $PASS passed, $FAIL failed"
if [ $((PASS + FAIL)) -eq 0 ]; then
    echo "SKIP: no validator ran"
    exit 77
fi
[ "$FAIL" -eq 0 ]
