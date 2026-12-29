#!/bin/zsh
# build.zsh [test]   deja la app universal en build/. "test" admite imágenes de disco (solo para pruebas).
set -eu
cd ${0:h}/..; B=build/mac; rm -rf $B; mkdir -p $B
app="build/Shine Unite and Flash.app"; flags=(); cflags=(); [[ ${1:-} == test ]] && { app="build/Prueba.app"; flags=(-D TESTDISKS); cflags=(-DTESTDISKS) }
rm -rf "$app"; mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
one() {
  local a=$1 t=$1-apple-macos13.0 o=$B/$1; mkdir -p $o
  clang++ -target $t -std=c++20 -O2 -Wall -Wextra -c engine/unite.cpp -o $o/unite.o
  clang -target $t -O2 -Wall -Wextra $cflags -c mac/device.c -o $o/device.o
  swiftc -suppress-warnings -target $t -O -swift-version 5 $flags -parse-as-library -import-objc-header mac/bridge.h mac/App.swift mac/Disks.swift $o/unite.o $o/device.o -lc++ -o $o/app
}
one arm64 & p1=$!; one x86_64 & p2=$!; wait $p1; wait $p2
lipo -create $B/arm64/app $B/x86_64/app -output "$app/Contents/MacOS/ShineUniteAndFlash"
cp mac/Info.plist "$app/Contents/"; cp mac/icon.icns "$app/Contents/Resources/"
codesign --force --options runtime -s - "$app"; echo "$app"
