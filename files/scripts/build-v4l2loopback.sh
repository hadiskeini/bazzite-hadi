#!/usr/bin/env bash
# Build stage "build" (silverblue-vm), after build-vm-setup.sh: builds RPM Fusion's v4l2loopback module for the kernel
# of the base image and leaves the kmod package and its userspace package in /out/v4l2loopback. Universal Blue's
# prebuilt kmods do not exist for aarch64.
set -euo pipefail

kernel=$(rpm -q kernel --qf '%{VERSION}-%{RELEASE}.%{ARCH}\n' | tail -n1)
# Its %post builds for the running kernel, which in CI is the runner's; the build below names the image's kernel.
dnf -y install --setopt=tsflags=noscripts akmod-v4l2loopback
akmods --force --kernels "$kernel" --kmod v4l2loopback
modinfo -k "$kernel" v4l2loopback > /dev/null || { cat /var/cache/akmods/v4l2loopback/*.failed.log; exit 1; }

out=/out/v4l2loopback
mkdir -p "$out"
cp /var/cache/akmods/v4l2loopback/kmod-v4l2loopback-*.rpm "$out/"
dnf download --destdir "$out" v4l2loopback
ls -l "$out"
