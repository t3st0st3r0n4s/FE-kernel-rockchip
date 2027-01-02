# OPi5U A14 — KernelSU Next update policy

- This is the complete cloud-build kernel source; the AOSP development tree is a partial overlay.
- Reconcile every tracked AOSP kernel path by blob and file mode before releasing; retain FE-only BSP files, and review overlay removals against history.
- KernelSU Next is built in (`CONFIG_KSU=y`), pinned to the latest selected stable release. Update the AOSP and FE gitlinks together; never float to an upstream branch.
- Current pin: v3.5.0 (`11c5ff88ed5da6dde1ffef055335352a37c36ae6`).
- The existing cloud workflow automatically runs on its own changes or KernelSU gitlink changes; kernel-only reconciliation is followed by a manual run or workflow update.
- Keep the previous qualified kernel commit available for rollback.

## Boot OTA compatibility

The pinned October 2026 target-files baseline is used to reproduce and replace only the boot Image. This is not a full ROM update.
The current config enables AP6XXX as a module rather than built-in; CONFIG_MODVERSIONS is enabled. The baseline provides no matching vendor module set.
The original boot command line and ramdisk contents are preserved except for the boot partition build timestamp, incremental and fingerprint; ROM identity, DTBO and vendor partitions are not updated. A cloud build is a candidate, not evidence of current ROM compatibility.
Before flashing, qualify against the intended ROM's boot parameters, DTBO, and matching installed modules (including AP6XXX).
