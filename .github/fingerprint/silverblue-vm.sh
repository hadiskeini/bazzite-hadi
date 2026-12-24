#!/usr/bin/env bash
# Everything silverblue-vm takes from outside its own files, one line each; the workflow hashes the output.
# A new kernel changes the base digest, so the v4l2loopback module is rebuilt with it; new Mesa or module
# versions alone come in with the weekly build.
set -euo pipefail
base=$(skopeo inspect --retry-times 3 --raw docker://quay.io/fedora/fedora-silverblue:45 | sha256sum | cut -c1-64)
echo "base=$base"
# All repo files except the PC-only ones, so a new input of this image counts without a change here. files/shared
# stays in: this image takes the hold-super extension from it.
files=$(git ls-files -s -- . ':!recipes/recipe.yml' ':!recipes/shared.yml' ':!recipes/pc.yml' ':!files/pc' \
  ':!files/src/holdsuper' ':!files/src/vkpace' ':!files/scripts/branding.sh' ':!files/scripts/brave-origin.sh' \
  ':!files/scripts/build-pc.sh' \
  ':!files/gschema-overrides/zz1-hadi.gschema.override' ':!files/gschema-overrides/zz1-pc.gschema.override' \
  ':!tools' ':!.github/fingerprint/bazzite-hadi.sh' ':!*.md' | sha256sum | cut -c1-64)
echo "files=$files"
