#!/bin/bash
# Builds the app and packs it as build/it.olografix.deeppacket.app.
#
#   TACTILITY_SDK_PATH=/path/to/TactilitySDK tools/build.sh
#
# Needs Docker (image espressif/idf:v5.5.2) and a TactilitySDK exported from the badge firmware:
# see "Building" in the README.
set -e
ID=it.olografix.deeppacket
cd "$(dirname "$0")/.."
: "${TACTILITY_SDK_PATH:?set TACTILITY_SDK_PATH to the TactilitySDK folder exported from the badge firmware}"
SDK=$(cd "$TACTILITY_SDK_PATH" && pwd)

rm -f "b2/$ID.app.elf"
# The last link step of the ESP-IDF project fails by design (an app has no app_main and its
# symbols are resolved by Tactility when it loads): what matters is that the app ELF comes out.
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$PWD":/app -v "$SDK":/sdk/TactilitySDK:ro -w /app \
    -e TACTILITY_SDK_PATH=/sdk/TactilitySDK \
    espressif/idf:v5.5.2 idf.py -B b2 build > build.log 2>&1 || true
if [ ! -f "b2/$ID.app.elf" ]; then
    grep -n "error" build.log | head -20
    echo "build failed: see build.log" >&2
    exit 1
fi

# A .app is a plain USTAR archive: the manifest and one ELF per platform.
rm -rf b2/pkg && mkdir -p b2/pkg/elf build
cp manifest.properties b2/pkg/
cp "b2/$ID.app.elf" b2/pkg/elf/esp32s3.elf
tar --format=ustar -C b2/pkg -cf "build/$ID.app" manifest.properties elf/esp32s3.elf
ls -l "build/$ID.app"
