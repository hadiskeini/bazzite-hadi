#!/usr/bin/env bash
# Last module of both images: equal content must give equal layers, so that an update downloads only what changed.
set -euo pipefail

# dnf's log of this build. Nothing on the host reads it.
rm -f /usr/lib/sysimage/libdnf5/transaction_history.sqlite*

# ostree sets each mtime to 0 on the host, so Python ignores a .pyc that holds the mtime of its source. Hash-based
# bytecode stays valid; the fixed hash seed and the one process (no -j) make it equal in each build.
py=$(python3 -c 'import sys; print(f"python{sys.version_info.major}.{sys.version_info.minor}")')
PYTHONHASHSEED=0 python3 -m compileall -qq -f --invalidation-mode unchecked-hash "/usr/lib/$py" "/usr/lib64/$py" ||
  echo "stable-layers: some Python files did not compile; they keep their old bytecode"

# The build leaves its own time on each file it writes. The Nushell directory is a read-only mount of the build.
find /usr /etc -xdev -path /usr/libexec/bluebuild/nu -prune -o -mmin -180 -exec touch -h -d @0 {} +
