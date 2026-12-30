#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/cmake-build-debug}"
PLUGIN_NAME="${PLUGIN_NAME:-QPlug Gain}"
PLUGIN="$BUILD/products/$PLUGIN_NAME.component"
AU_INSTALL="$HOME/Library/Audio/Plug-Ins/Components/$PLUGIN_NAME.component"

# Component type, subtype and manufacturer codes, as declared to clap-wrapper
AU_TYPE="${AU_TYPE:-aufx}"
AU_SUBTYPE="${AU_SUBTYPE:-QGan}"
AU_MFR="${AU_MFR:-QPlg}"

if [ ! -d "$PLUGIN" ]; then
    echo "ERROR: AUv2 not built. Build it first; looked in $BUILD/products"
    exit 1
fi

# auval requires the component to be registered (copied to Components folder).
# ditto overwrites the bundle in place; cp -r would nest it inside an
# existing one.
# Never install a bundle the system cannot register. clap-wrapper's plist
# merge runs only when the AUv2 target relinks, so a reconfigure without a
# rebuild leaves a plist with no AudioComponents (see
# cmake/q_plug_auv2_plist.cmake).
if ! grep -q AudioComponents "$PLUGIN/Contents/Info.plist"; then
    echo "ERROR: $PLUGIN has no AudioComponents entry in its Info.plist."
    echo "  Run cmake --build first; a reconfigure alone leaves it broken."
    exit 1
fi

echo "Installing component for auval..."
# ditto copies over a bundle but leaves behind anything the new one no
# longer carries, a font dropped from the resources for instance, so
# remove the installed copy first. It is ours, put there by this script.
rm -rf "$AU_INSTALL"
ditto "$PLUGIN" "$AU_INSTALL"
# The system normally registers the component on its own once the bundle
# lands, so wait for that first. Restarting AudioComponentRegistrar forces a
# rescan of every component on the machine, which takes minutes and must
# never be done repeatedly, so it is used at most once, and only if the
# system has not picked the component up on its own.
# The version the installed bundle declares, and the one the registry
# serves. They disagree when AudioComponentRegistrar still holds an older
# registration for this bundle: the description a host reads is then the
# old one, so a rebuilt plugin is offered with its old channel layout and
# fails to open, showing an empty window. Copying the bundle again does not
# clear it and neither does touching it; only a registrar restart does.
bundle_version()
{
    plutil -extract AudioComponents.0.version raw \
        "$AU_INSTALL/Contents/Info.plist" 2>/dev/null || true
}

# auval prints "Component Version: 0.1.1 (0x101)"
registry_version()
{
    printf '%s\n' "$1" |
        sed -n 's/.*Component Version:.*(0x\([0-9a-fA-F]*\)).*/\1/p' | head -1
}

# Registration is not one step. The registrar can answer for a component
# before it can serve that component's description, and auval then finds it
# but cannot read its name strings or version: it reports -50 and fails
# before it has validated anything, even though the component instantiates
# a moment later. That is the same not-yet-registered condition as a
# component the registrar has never heard of, and the same wait clears it.
not_registered()
{
    printf '%s\n' "$1" |
        grep -q \
            -e "didn't find the component" \
            -e "Cannot get Component's Name strings" \
            -e "Error from retrieving Component Version"
}

run_auval()
{
    local tries=15 restarted=0 status out want got
    while :; do
        status=0
        out=$(auval -v "$AU_TYPE" "$AU_SUBTYPE" "$AU_MFR" 2>&1) || status=$?
        if not_registered "$out"
        then
            if [ "$tries" -gt 0 ]; then
                echo "  waiting for the component to be registered..."
                sleep 2
                tries=$((tries-1))
                continue
            fi
            if [ "$restarted" -eq 0 ]; then
                echo "  not registered after 30s; restarting the registrar once"
                killall -9 AudioComponentRegistrar 2>/dev/null || true
                restarted=1
                tries=90
                continue
            fi
        fi

        want=$(bundle_version)
        got=$(registry_version "$out")
        if [ -n "$want" ] && [ -n "$got" ] &&
           [ "$want" -ne "$((16#$got))" ] && [ "$restarted" -eq 0 ]
        then
            echo "  the registry serves version $((16#$got)), the bundle" \
                 "declares $want"
            echo "  restarting the registrar once to clear the stale entry"
            killall AudioComponentRegistrar 2>/dev/null || true
            restarted=1
            sleep 20
            continue
        fi
        if [ -n "$want" ] && [ -n "$got" ] && [ "$want" -ne "$((16#$got))" ]
        then
            echo "  WARNING: the registry still serves version" \
                 "$((16#$got)), not $want. Hosts will read the old" \
                 "description; quit them before trying again."
        fi

        echo "$out"
        return "$status"
    done
}

PASS=0
FAIL=0

# ------------------------------------------------------------------
# auval  (type/subtype/mfr from AUV2_INSTRUMENT_TYPE / SUBTYPE / MFR)
# ------------------------------------------------------------------
if command -v auval &>/dev/null; then
    echo "=== auval ==="
    if run_auval
    then
        PASS=$((PASS+1))
    else
        FAIL=$((FAIL+1))
    fi
else
    echo "SKIP: auval not found (macOS only)"
fi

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

if [ -n "$PLUGINVAL_BIN" ]; then
    echo "=== pluginval (AU) ==="
    if "$PLUGINVAL_BIN" --validate-in-process --strictness-level 10 "$PLUGIN"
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

echo ""
echo "Results: $PASS passed, $FAIL failed"
if [ $((PASS + FAIL)) -eq 0 ]; then
    echo "SKIP: no validator ran"
    exit 77
fi
[ "$FAIL" -eq 0 ]
