#!/usr/bin/env bash
# Build stage "build" (bazzite-hadi): the C programs from /src into /out, and scyrox-tools as a venv in its final path.
set -euo pipefail
dnf -y install gcc vulkan-headers python3 git
harden=(-D_FORTIFY_SOURCE=3 -fstack-protector-strong -fstack-clash-protection -Wl,-z,relro,-z,now)
mkdir -p /out
gcc -O2 -Wall -Wextra "${harden[@]}" -fPIE -pie -o /out/holdsuper /src/holdsuper/holdsuper.c
gcc -O2 -Wall -Wno-misleading-indentation "${harden[@]}" -shared -fPIC -o /out/libvkpace.so /src/vkpace/vkpace.c -lm -lpthread

# Pinned commit: the repo has no tags. Bump it here to update.
scyrox=ae8d7e32513f0a09ba8347cd8fbe95493e57de91
venv=/usr/lib/scyrox-tools
python3 -m venv "$venv"
"$venv/bin/pip" install --no-cache-dir --no-compile "git+https://github.com/hadiskeini/scyrox-tools@$scyrox"
"$venv/bin/pip" uninstall -y pip
# Hash-based bytecode: see stable-layers.sh.
find "$venv" -name __pycache__ -prune -exec rm -rf {} +
PYTHONHASHSEED=0 python3 -m compileall -q --invalidation-mode unchecked-hash "$venv"
