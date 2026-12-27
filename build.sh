#!/bin/sh
# Builds AppRecipes.RadioBoost.asi. The compilers of llvm-mingw must be in PATH.
set -e
cd "$(dirname "$0")"
i686-w64-mingw32-clang -O2 -Wall -Wextra -shared -static -s -o AppRecipes.RadioBoost.asi radio_boost.c
