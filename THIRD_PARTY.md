# Provenance and notices

This repository combines contributions under different licenses. File-level
SPDX identifiers and third-party notices take precedence over the default in
`LICENSE`. No rights to redistribute device firmware are asserted.

- **Linux kernel:** based on Linux 6.18.67, commit
  [`18432203ad73e7a43af5a25973d8c8f0746a8121`](https://github.com/gregkh/linux/commit/18432203ad73e7a43af5a25973d8c8f0746a8121).
  Original notices and licenses apply; see `COPYING` and `LICENSES/`.
- **NixOS Cloud Key port:** `kernel/platform.patch` incorporates work from
  [nixos-cloudkey-gen2](https://github.com/johnpwhite/nixos-cloudkey-gen2/tree/c981cc01ec17243acb51f78ebc8f5aae080b9d8a),
  revision `c981cc01ec17243acb51f78ebc8f5aae080b9d8a`. Its general MIT
  notice is in `licenses/nixos-cloudkey-gen2-MIT`; its kernel patches and
  device-tree files have the individual licenses stated in their headers.
  The original patches attribute the APCS clock, QFPROM and cpufreq work to
  **Vladimir Lypak**, CPR4 to **Vldly**, interconnect work to **Dmitry
  Baryshkov**, and Cloud Key integration patches to **nixos-cloudkey-gen2**
  contributors. See that revision's `hardware/ubiquiti-uck-g2-plus/patches/`
  for original patch headers, dates and signed-off-by lines.
- **Board device tree:** the NixOS port identifies the earlier
  [jmewing/uckp-gen2 board file](https://github.com/jmewing/uckp-gen2/blob/2294c84d4ae6dda0395a025ac6762977b2383c78/kernel-port/msm8953-ubiquiti-uck.dts)
  by Jeremy Ewing as BSD-3-Clause, and that file describes a port from
  the Ubiquiti vendor `apq8053-ck-plus.dts` and `msm8953-ck-plus.dtsi`.
  Those vendor files carry GPL-2.0-only notices and, respectively,
  `Copyright (c) 2016-2017, The Linux Foundation` and
  `Copyright (c) 2015-2016, The Linux Foundation`. The combined board
  file in `kernel/platform.patch` is conservatively marked
  `GPL-2.0-only AND BSD-3-Clause`; the earlier BSD attribution and terms
  remain applicable. This records the known chain, not a determination
  of what portions are copyrightable or a claim of permission to offer
  the vendor-derived material under BSD terms alone.
- **Venus:** the HFI3 power prototype draws on the
  [MSM8937 series](https://kernelthread.org/t/20261224-b4-msm8937-venus-v3-0-9e01cb0176b4%40proton.me).
  The H.264 and runtime-PM backport derives from
  [Dmitry Baryshkov's series](https://lore.kernel.org/linux-arm-msm/20261222-venus-venc-v1-0-4ead6eabb812@oss.qualcomm.com/).
- **Adreno:** `kernel/gpu/a5xx-submit-stats.patch` adapts
  [Fabricio Akio's A5xx submission-stat series](https://lore-kernel.gnuweeb.org/dri-devel/20261031-a5xx-submit-stats-v1-0-16a67ac96edd%40gmail.com/T/).
- **Spleen:** the dashboard's font tables derive from Spleen by Frederic
  Cambus. The complete BSD-2-Clause copyright notice, terms and disclaimer
  are retained in `oled/fonts.h` and `oled/vendor/LICENSE-Spleen`.
- **Project work:** integration, testing, adaptations, documentation and
  other project-authored contributions were developed at Chris Sexton's
  direction with assistance from **OpenAI Codex**. This attribution identifies
  the tool's role and does not assert that the tool holds copyright.

Earlier commits in this repository reproduced the intermediate BSD-only board
label and did not include every notice recorded above. The current license and
attribution files supersede that earlier metadata; those historical commits
should not be interpreted as granting BSD-only rights to the vendor-derived
combination.
