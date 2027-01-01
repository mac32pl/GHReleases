#!/bin/sh
# Generuje zasoby i buduje program oraz narzedzie testowe.
set -e
cd "$(dirname "$0")"
[ -f src/anchors.h ] || python3 tools/gen_anchors.py tools/ca-bundle.pem > src/anchors.h
[ -f res/app.ico ] || python3 tools/gen_icon.py res/app.ico
make -j"$(nproc)" B="${B:-build}" all test
