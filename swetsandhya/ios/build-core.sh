#!/bin/bash
# Builds the C++ core and everything it needs for iPhones and the simulator, and puts
# two frameworks for Xcode in Frameworks. For a Mac with Xcode and CMake.
#
#   bash build-core.sh 2>&1 | tee build-core.log
#
# GitHub's Mac runs it for every change (.github/workflows/iphone.yml).
set -euo pipefail
cd "$(dirname "$0")"

here="$PWD"
core="$(cd ../../core && pwd)"
work="$here/build"

stop() { echo "STOPPED: $*" >&2; exit 1; }

# What is missing shows here rather than halfway.
[ "$(uname -s)" = Darwin ] || stop "this needs a Mac."
command -v cmake >/dev/null || stop "CMake is not found. See step 2 in README.md."
xcodebuild -version >/dev/null 2>&1 || stop "Xcode is not found or not set up. See step 1 in README.md."
for sdk in iphoneos iphonesimulator; do
  xcrun --sdk "$sdk" --show-sdk-path >/dev/null 2>&1 || stop "Xcode has no iOS part ($sdk). See step 1 in README.md."
done
# For whoever has to read the log.
sw_vers
uname -m
xcodebuild -version
cmake --version

jobs="$(sysctl -n hw.logicalcpu)"

# The simulator runs on the Mac's own kind of processor: arm64, or x86_64 on an Intel Mac.
libraries=()
for platform in ios-arm64 "ios-simulator-$(uname -m)"; do
  # OpenCV, PCRE2, utf8proc and ONNX Runtime, and the four models. The tiny one is
  # fetched for phones without asking for it.
  cmake "-DPLATFORM=$platform" -P "$core/deps/build.cmake"

  case "$platform" in
    *simulator*) sdk=iphonesimulator ;;
    *) sdk=iphoneos ;;
  esac
  arch="${platform##*-}"
  deps="$core/deps/$platform"

  # The same kind of build as in deps/build.cmake.
  cmake -S "$core" -B "$work/$platform" -G "Unix Makefiles" \
    -DCMAKE_SYSTEM_NAME=iOS "-DCMAKE_SYSTEM_PROCESSOR=$arch" "-DCMAKE_OSX_SYSROOT=$sdk" \
    "-DCMAKE_OSX_ARCHITECTURES=$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 -DCMAKE_BUILD_TYPE=Release \
    "-DMEDREC_DEPS=$deps" -DMEDREC_SHARED=OFF -DMEDREC_TOOLS=OFF
  cmake --build "$work/$platform" --parallel "$jobs"

  # One library with the core, OpenCV, PCRE2 and utf8proc. ONNX Runtime stays apart.
  parts=("$work/$platform/libmedrec_core.a")
  while IFS= read -r part; do parts+=("$part"); done \
    < <(find "$deps/lib" -name '*.a' ! -name 'libpcre2-posix.a')
  mkdir -p "$work/$platform/all"
  xcrun libtool -static -no_warning_for_no_symbols -o "$work/$platform/all/libmedrec.a" "${parts[@]}"
  libraries+=(-library "$work/$platform/all/libmedrec.a")
done

# The app opens only with all of them.
for model in PP-OCRv6_det_small PP-OCRv6_rec_small PP-OCRv6_rec_tiny ch_ppocr_mobile_v2.0_cls_mobile; do
  [ -s "$core/models/$model.onnx" ] || stop "core/models/$model.onnx is missing."
done

rm -rf "$here/Frameworks"
mkdir -p "$here/Frameworks"
xcodebuild -create-xcframework "${libraries[@]}" -output "$here/Frameworks/medrec.xcframework"
cp -R "$core/deps/ios-arm64/onnxruntime/onnxruntime.xcframework" "$here/Frameworks/"
echo "Ready. Open SwetSandhya.xcodeproj."
