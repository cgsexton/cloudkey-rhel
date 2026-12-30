# Cloud Key Gen2 Plus: UBI 9 and Linux

This entire repository is mostly a personal fight to make use of hardware sitting unused in my utility closet. I used codex for much of the work, steering it as necessary to achieve my goals. A new, supported kernel and distro, screen support, encoding support via Adreno and Venus, as well as enabling bluetooth. I explored existing work and it didn't satisfy what I wanted out of the hardware. In the two other ports/repos I tested, neither handled the power work to enable all 8 cores and didn't handle things like shutdown, GPU, encoders, etc. The GPIOs for power are still a little questionable - none of the existing ports handle it, but this does via a custom shutdown routine that does just enough to tell the GPIOs what they need for a full power off. I added a rudimentary OLED display that displays basic statistics, two screens, shutting off for 5 seconds after. The original recovery path is left untouched, so in case of emergency, just reflash it. 

Note I originally targeted a UBI RHEL 9 build, but ended up utilizing the centos 9 appstream repos for needed support. Either way, the device actually runs reasonably well compared to the alternatives I tried, and in the age of AI, I don't want to have a compute device on my network running a 3.x kernel.

Source for an experimental Ubiquiti Cloud Key Gen2 Plus (APQ8053/MSM8953) port: UBI 9 userspace, OLED dashboard, CPU scaling, Bluetooth, Adreno accounting and Venus H.264. This is **not a turnkey installer**: a clean-device build and install have not yet been verified. Keep a complete boot and data backup and a working vendor recovery.

## Source

- `kernel/platform.patch` and `kernel/config`: platform changes and kernel configuration against Linux stable commit `18432203ad73e7a43af5a25973d8c8f0746a8121` (`6.18.67`). `kernel/fixed-regulator.patch` contains the shutdown regulator change.
- `kernel/venus/`: HFI3 resource, power, IOMMU and H.264 fixes plus the device-tree fragment and guarded encoder service. Apply the patches in the order listed below. The DT fragment deliberately defaults to disabled and reserves memory even then: review memory ownership before using it.
- `kernel/cpu4-xo.patch`, `kernel/gpu/`, `kernel/bluetooth/` and `bluetooth/`: CPU clock, GPU accounting and Bluetooth work. Bluetooth MAC+1 is an opt-in choice and does **not** guarantee a unique address.
- `power/`: guarded powered-halt kernel module; `oled/`: C++ dashboard and Spleen font license; `boot/`: UBI 9 bootstrap examples. The bootstrap init contains device-specific partition labels and numbers—verify them for your device.

## Kernel patch order

Start from the pinned Linux tree and apply `kernel/platform.patch`, `kernel/fixed-regulator.patch`, and `kernel/cpu4-xo.patch`. Then apply these Venus patches in order: `hfi3-power-prototype.patch`, `msm8953-resources-prototype.patch`, `msm8953-iova-prototype.patch`, `msm8953-bind-prototype.patch`, `msm8953-gdsc-prototype.patch`, `upstream-hfi3-encode-fixes.patch`, `msm8953-joined-header.patch`. Apply the optional GPU and Bluetooth patches separately. For example:

```sh
(
set -e
git clone https://github.com/gregkh/linux.git linux
git -C linux checkout 18432203ad73e7a43af5a25973d8c8f0746a8121
for p in kernel/platform.patch kernel/fixed-regulator.patch kernel/cpu4-xo.patch \
  kernel/venus/hfi3-power-prototype.patch kernel/venus/msm8953-resources-prototype.patch \
  kernel/venus/msm8953-iova-prototype.patch kernel/venus/msm8953-bind-prototype.patch \
  kernel/venus/msm8953-gdsc-prototype.patch kernel/venus/upstream-hfi3-encode-fixes.patch \
  kernel/venus/msm8953-joined-header.patch; do
  git -C linux apply "$(pwd)/$p"
done
)
```

`kernel/Dockerfile` supplies the cross-build tools; `kernel/config` is the reference config. To try a clean build, copy `kernel/venus/msm8953-venus-research.dtsi` into `linux/arch/arm64/boot/dts/qcom/`, include it from `msm8953-ubiquiti-uck-g2-plus.dts`, and set the Venus node to `status = "okay"` after reviewing the reservation. Then:

```sh
cp kernel/config linux/.config
docker build -f kernel/Dockerfile -t cloudkey-kernel-build .
docker run --rm --user "$(id -u):$(id -g)" \
  --mount "type=bind,src=$(pwd)/linux,dst=/work" cloudkey-kernel-build \
  sh -c 'make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- olddefconfig && make -j"$(nproc)" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- Image modules qcom/msm8953-ubiquiti-uck-g2-plus.dtb'
```

Assemble and review the DT and matching boot image for your own device; the recipe and kernel/DT rebuild have not yet been validated on a clean checkout.

For the UBI bootstrap Dockerfile, supply your own ARM64 static BusyBox as `boot/busybox` and your own public SSH key as `boot/authorized_keys`; neither is included. The device currently needs separately acquired Venus and Bluetooth firmware. **No firmware, prebuilt images, backups, credentials, logs or test outputs are included.** Obtain firmware only where you have the right to use it.

## Encoding

The `power/` loaders and the guarded encoder service in `kernel/venus/` are pinned to the tested device's kernel and boot image and are provided as a reference, not a generic installer. After configuring the service, install the helper with `install -m 0755 kernel/venus/cloudkey-encode /usr/local/bin/cloudkey-encode`. `cloudkey-encode INPUT OUTPUT [BITRATE]` pads video to 128-pixel width and 32-pixel height alignment, encodes H.264 using Venus and omits audio. It does not overwrite output. Padding changes the encoded dimensions. Without padding, the tested FFmpeg 7.1.6 can crash on e.g. 1080-line input.

Short synthetic tests: 1920x1088 ~64 fps; 2560x1440 ~37 fps; 3840x2176 ~27.5 fps. All decoded correctly. These are not sustained or camera benchmarks. The encoder is experimental, DMA-BUF zero-copy is untested, and firmware/IOMMU compatibility and recovery are board-dependent.

## Licensing

Project-authored contributions are offered under GPL-2.0-only, to the extent
of the contributors' rights; see `LICENSE`. Third-party code retains its own
notices and terms, including the NixOS port's MIT notice, kernel file SPDX
identifiers and Spleen's BSD-2-Clause license. The combined board file is
marked GPL-2.0-only AND BSD-3-Clause because of its documented vendor and
upstream provenance. See `THIRD_PARTY.md`, `COPYING`, `LICENSES/`,
`licenses/nixos-cloudkey-gen2-MIT` and `oled/vendor/LICENSE-Spleen`.
No rights to redistribute third-party device firmware are asserted.

## Credits

CPU clock and operating-point work derives from the [msm8953-mainline fork](https://github.com/msm8953-mainline) and its contributors (see the source comments). Venus power sequencing draws on the [MSM8937 series](https://kernelthread.org/t/20261224-b4-msm8937-venus-v3-0-9e01cb0176b4%40proton.me); the HFI encoder fixes derive from [Dmitry Baryshkov’s Venus series](https://lore.kernel.org/linux-arm-msm/20261222-venus-venc-v1-0-4ead6eabb812@oss.qualcomm.com/). GPU accounting adapts [Fabricio Akio’s A5xx submit-stat series](https://lore-kernel.gnuweeb.org/dri-devel/20261031-a5xx-submit-stats-v1-0-16a67ac96edd%40gmail.com/T/). Preserve the notices in the original sources.
