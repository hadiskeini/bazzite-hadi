# OmacVM GPU parts for silverblue-vm

From OmacVM.app 3.2.18 (commit 61c2de6f), `src/app/guest/`, MIT licence (`LICENSE.omacvm`). The patch
changes the Linux virtio-gpu driver (GPL-2.0); the module built from it is GPL-2.0.

- `linux-virtio-gpu-damage-clips.patch`: the virtio-gpu driver with Linux 7.4's damage fix (the Mac draws only what
  changed).
- `omacvm_drv_video.c`: VA-API driver shim in front of Mesa's virtio_gpu driver (video decoding on the Mac).
- `omacvm_egl.c`: glvnd EGL vendor library in front of Mesa (picture size of decoded video; Ghostty's driver: Zink
  with OmacVM's switch "Ghostty on the Mac's GPU", else llvmpipe).

Built by `files/scripts/build-omacvm-gpu.sh` in the stage "omacvm-gpu" of `recipes/vm.yml`.
