#!/usr/bin/env bash
# Build stage "build" (both images): Brave's EGL vendor from /src/egl-yuv709 into /out. The script before it installs gcc.
set -euo pipefail
mkdir -p /out
gcc -O2 -Wall -fPIC -shared -D_FORTIFY_SOURCE=3 -fstack-protector-strong -fstack-clash-protection \
  -Wl,-z,relro,-z,now -o /out/libEGL_yuv709.so.0 /src/egl-yuv709/egl-yuv709.c -ldl
