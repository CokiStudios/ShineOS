#!/bin/zsh
# Compila el .exe desde macOS con MinGW-w64. No necesita instalar nada en Windows.
set -eu
cd ${0:h}; mkdir -p ../build
x86_64-w64-mingw32-windres app.rc -o ../build/app.res.o
x86_64-w64-mingw32-g++ -std=c++20 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -municode -mwindows -static -s \
  main.cpp disk.cpp ../engine/unite.cpp ../build/app.res.o -o ../build/ShineUniteAndFlash.exe -lbcrypt -lcomctl32 -lole32 -luuid -lshell32 -lgdi32
ls -l ../build/ShineUniteAndFlash.exe
