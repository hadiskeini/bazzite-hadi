#!/usr/bin/env bash
# Everything bazzite-hadi takes from outside its own files, one line each; the workflow hashes the output.
set -euo pipefail
# Assign first, then print: "echo x=$(...)" hides a failed command from set -e.
fetch() { curl -fsSL --retry 3 --retry-all-errors "$@"; }
base=$(skopeo inspect --retry-times 3 --raw docker://ghcr.io/ublue-os/bazzite-gnome:testing | sha256sum | cut -c1-64)
echo "base=$base"
brave=$(fetch -H "Authorization: Bearer $GH_TOKEN" 'https://api.github.com/repos/brave/brave-browser/releases?per_page=100' \
  | jq -r '[.[].assets[].name | select(test("^brave-origin-beta-[0-9.]+-1\\.x86_64\\.rpm$"))][0]')
echo "brave=$brave"
lact=$(fetch 'https://copr.fedorainfracloud.org/api_3/package/?ownername=ilyaz&projectname=LACT&packagename=lact&with_latest_succeeded_build=true' \
  | jq -r '.builds.latest_succeeded.source_package.version // "unknown"')
echo "lact=$lact"
extensions=$(for pk in 307 352 3960; do
  fetch "https://extensions.gnome.org/extension-info/?pk=$pk&shell_version=51" | jq -er .version || exit 1
done | paste -sd, -)
echo "extensions=$extensions"
# The repo files this image is built from: a change to the VM image alone does not rebuild this one.
files=$(git ls-files -s -- . ':!recipes/vm.yml' ':!recipes/vm-host.yml' ':!files/vm' ':!files/src/omacvm-*' \
  ':!files/scripts/*vm-*' ':!files/scripts/build-v4l2loopback.sh' ':!tools' ':!.github/fingerprint/silverblue-vm.sh' \
  ':!*.md' | sha256sum | cut -c1-64)
echo "files=$files"
