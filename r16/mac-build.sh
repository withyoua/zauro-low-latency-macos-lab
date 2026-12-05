#!/bin/bash
set -Eeuo pipefail
trap 'echo "Build failed at line $LINENO" >&2' ERR
verify_universal() {
  local slices
  slices="$(/usr/bin/lipo -archs "$1")"
  printf '%s: %s\n' "$1" "$slices"
  [[ " $slices " == *" arm64 "* && " $slices " == *" x86_64 "* ]]
}
root="$(pwd)"
name='zAuro Pro 2D-3D Upmixer'
outer="$name 0.4.1 Low Latency"
mkdir -p "$root/proof" "$root/staging/Library/Audio/Plug-Ins/VST3" "$root/stock"
git init -q JUCE
git -C JUCE fetch -q --depth=1 https://github.com/juce-framework/JUCE.git 51a8a6d7aeae7326956d747737ccf1575e61e209
git -C JUCE checkout -q FETCH_HEAD
python3 r16/native_editor.py "$root/JUCE"
cmake -S r16 -B build-r16 -G Xcode -DJUCE_DIR="$root/JUCE" '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0
cmake --build build-r16 --config Release --target NativeAll_VST3 WideRack --parallel 3
product="$root/staging/Library/Audio/Plug-Ins/VST3/$outer.vst3"
ditto "build-r16/NativeAll_artefacts/Release/VST3/$outer.vst3" "$product"
tar -xzf vendor/engine-0.4.1.tgz -C "$root/stock"
stock="$root/stock/$name.vst3"
res="$product/Contents/Resources"
inner="$res/Engine/$name.vst3"
mkdir -p "$res/Engine"
ditto "$stock" "$inner"
python3 wide/mac959.py "$stock/Contents/MacOS/$name" "$inner/Contents/MacOS/$name"
ditto r16/LateRear "$res/LateRear"
cp r16/pffft/LICENSE.txt "$res/PFFFT-LICENSE.txt"
mkdir -p "$res/Notices"
cp vendor/*.md "$res/Notices/"
chmod +x "$stock/Contents/MacOS/$name" "$inner/Contents/MacOS/$name"
verify_universal "$inner/Contents/MacOS/$name"
verify_universal "$product/Contents/MacOS/$outer"
codesign --force --sign - "$stock"
codesign --force --sign - "$inner"
codesign --force --sign - "$product"
codesign --verify --deep --strict "$product"
host="$root/build-r16/WideRack_artefacts/Release/WideRack"
verify_universal "$host"
python3 -m venv "$root/.test-venv"
"$root/.test-venv/bin/pip" -q install numpy
