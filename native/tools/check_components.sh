#!/usr/bin/env bash
# Run in the SDK root after fetching both source locks.
set -euo pipefail
src=$(cd "$1" && pwd)
build=$2
args=()
for name in types core charset crypto deflate png jpeg jp2 jbig2 ccitt pdf ir geometry unicode shaping font layout color raster graphics render; do
  upper=$(printf '%s' "$name" | tr '[:lower:]' '[:upper:]')
  test -f "$src/quirewise-$name/CMakeLists.txt"
  args+=("-DQUIREWISE_${upper}_SOURCE_DIR=$src/quirewise-$name")
done
for option in PDF_BUILD_IR PDF_BUILD_EDIT PDF_BUILD_PAGED PDF_USE_GEOMETRY \
  PDF_USE_UNICODE PDF_USE_UNICODE_NORMALIZATION PDF_USE_SHAPING PDF_USE_FONT \
  PDF_USE_LAYOUT PDF_USE_UAX14_LINE_BREAK PDF_SDK_USE_COLOR PDF_SDK_USE_RASTER \
  PDF_SDK_USE_GRAPHICS PDF_SDK_USE_UNICODE IR_BUILD_TEXT IR_BUILD_BINARY IR_BUILD_PAGED; do
  args+=("-DQUIREWISE_${option}=ON")
done
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON "${args[@]}"
cmake --build "$build" --config Release --parallel 3
ctest --test-dir "$build" -C Release --no-tests=error --output-on-failure
cmake --install "$build" --config Release --prefix "$build/install"
