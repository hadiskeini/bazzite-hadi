[![bluebuild](https://github.com/hadiskeini/bazzite-hadi/actions/workflows/build.yml/badge.svg)](https://github.com/hadiskeini/bazzite-hadi/actions/workflows/build.yml)
# bazzite-hadi

The OS images for two machines, built with [BlueBuild](https://blue-build.org):

- `ghcr.io/hadiskeini/bazzite-hadi` — pc-bazzite: Bazzite GNOME (testing) with Fedora branding, trimmed, and the
  machine's system config built in. x86_64.
- `ghcr.io/hadiskeini/silverblue-vm` — vm-silverblue: Fedora Silverblue 45 in OmacVM.app on a MacBook, with the
  VM's system config and the Mac camera module built in. aarch64, built on GitHub's arm64 runner.

- `recipes/recipe.yml` — pc-bazzite: base image, build stages, module order
- `recipes/shared.yml` — preferences valid on any Bazzite machine
- `recipes/pc.yml` — facts about pc-bazzite (hardware, kernel arguments, masks)
- `recipes/vm.yml` — vm-silverblue: base image, build stages, module order
- `recipes/egl-yuv709.yml` — both images: Brave's EGL vendor that corrects BT.709 colours of hardware-decoded video
- `recipes/vm-host.yml` — facts about vm-silverblue (the H.264/HEVC drivers, the camera module, OmacVM's GPU driver and
  shims, OmacVM udev rules)
- `docs/quirks.md` — workarounds that exist only because of a gap elsewhere, and when to check them
- `files/` — files copied into the images, sources for the build stages, build scripts
- `.github/workflows/image.yml` — one image: check inputs, build, test the ostree import, move `latest`;
  `build.yml` runs it once per image. `.github/fingerprint/<image>.sh` lists each image's inputs, so a change
  to one image does not rebuild the other.

Third-party actions are pinned to a commit. To update one, get the commit of the new tag with
`gh api repos/<owner>/<repo>/commits/<tag> --jq .sha`, then change the SHA and the version comment. Do not use the
SHA from `git/ref/tags`: for an annotated tag it is the tag object, not the commit.

The BlueBuild CLI is pinned too: `cli_version` in `image.yml` is an exact release tag of `blue-build/cli`. Update it by
hand to the newest tag from `gh api repos/blue-build/cli/releases/latest --jq .tag_name`.

Home config, Flatpaks and Homebrew stay in the `home` repo.

## Switch to it

```
sudo bootc switch ghcr.io/hadiskeini/bazzite-hadi:latest   # pc-bazzite
sudo bootc switch ghcr.io/hadiskeini/silverblue-vm:latest  # vm-silverblue
```

Only `bootc` applies the kernel arguments in `/usr/lib/bootc/kargs.d`. After the reboot, check `/proc/cmdline`.
