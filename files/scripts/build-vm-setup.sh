#!/usr/bin/env bash
# Build stage "build" (silverblue-vm), first script: the toolchain and the headers of the base image's kernel for the
# build scripts after it. The stage runs on the same base as the image, so `rpm -q kernel` is the kernel that boots.
set -euo pipefail

kernel=$(rpm -q kernel --qf '%{VERSION}-%{RELEASE}.%{ARCH}\n' | tail -n1)
dnf -y install "https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm"
# The mirrors can lag a new kernel by a day or more; Koji has every build. kernel-devel-matched comes along:
# akmods requires it, and the mirrors' older one pins an older kernel-devel.
install_kernel_devel() {
  dnf -y install "kernel-devel-$kernel" "$@" && return
  local rest=${kernel#*-}
  local koji="https://kojipkgs.fedoraproject.org/packages/kernel/${kernel%%-*}/${rest%.*}/${rest##*.}"
  dnf -y install "$koji/kernel-devel-$kernel.rpm" "$koji/kernel-devel-matched-$kernel.rpm" "$@"
}
install_kernel_devel akmods gcc make patch kmod elfutils-libelf-devel libva-devel libglvnd-devel
