#!/usr/bin/env python3
"""Repack the BOARD-passed Android 14 boot header v2 with a new kernel Image.

Refuse to continue unless the original boot.img is reproduced byte-for-byte
from its existing kernel, ramdisk, second image and header parameters.
"""
import argparse
import gzip
import hashlib
import struct
import subprocess
import tempfile
import zipfile
from pathlib import Path
from datetime import datetime, timezone

BOOT_SHA = "6e235eb05bc1492e58e811c0e30831e5d1ca93dcd24df6c94aebe381bc2924fd"
BOOT_MAX = 67108864
BOOT_PROP = b"system/etc/ramdisk/build.prop"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def aligned(n, size):
    return (n + size - 1) // size * size


def unpack_boot(boot):
    if len(boot) < 1660 or boot[:8] != b"ANDROID!":
        raise ValueError("not an Android boot image")
    kernel_size, ramdisk_size, second_size = (struct.unpack_from("<I", boot, o)[0] for o in (8, 16, 24))
    page_size, version, osver = struct.unpack_from("<III", boot, 36)
    if version != 2 or page_size not in (2048, 4096, 8192, 16384):
        raise ValueError(f"unsupported boot header v{version}, page {page_size}")
    recovery_dtbo_size = struct.unpack_from("<I", boot, 1632)[0]
    dtb_size = struct.unpack_from("<I", boot, 1648)[0]
    if recovery_dtbo_size or dtb_size:
        raise ValueError("unexpected recovery DTBO or DTB; repacking must preserve these explicitly")
    year, month = 2000 + ((osver >> 4) & 0x7f), osver & 15
    major, minor, patch = (osver >> 25) & 0x7f, (osver >> 18) & 0x7f, (osver >> 11) & 0x7f
    if not 1 <= month <= 12:
        raise ValueError("invalid boot patch month")
    cmdline = (boot[64:576].split(b"\0", 1)[0] + boot[608:1632].split(b"\0", 1)[0]).decode("utf-8")
    board = boot[48:64].split(b"\0", 1)[0].decode("ascii")
    kernel_at = page_size
    ramdisk_at = kernel_at + aligned(kernel_size, page_size)
    second_at = ramdisk_at + aligned(ramdisk_size, page_size)
    if second_at + second_size > len(boot):
        raise ValueError("truncated boot partition image")
    return {
        "kernel": boot[kernel_at:kernel_at + kernel_size],
        "ramdisk": boot[ramdisk_at:ramdisk_at + ramdisk_size],
        "second": boot[second_at:second_at + second_size],
        "page": page_size, "cmdline": cmdline, "board": board,
        "version": f"{major}.{minor}.{patch}", "patch": f"{year:04d}-{month:02d}-01",
    }


def update_boot_props(data, timestamp):
    """Advance only the boot partition identity, not the ROM build identity."""
    text = data.decode("utf-8")
    props = dict(line.split("=", 1) for line in text.splitlines()
                 if "=" in line and not line.startswith("#"))
    prefix = "ro.bootimage.build."
    old_timestamp = int(props[prefix + "date.utc"])
    old_incremental = props[prefix + "version.incremental"]
    if timestamp <= old_timestamp:
        raise ValueError("boot build timestamp must advance")
    incremental = str(timestamp)
    updates = {
        prefix + "date.utc": incremental,
        prefix + "date": datetime.fromtimestamp(timestamp, timezone.utc).strftime(
            "%a %b %d %H:%M:%S UTC %Y"),
        prefix + "version.incremental": incremental,
    }
    fingerprint_key = prefix + "fingerprint"
    if fingerprint_key in props:
        parts = props[fingerprint_key].split(":")
        release_id, previous = parts[1].rsplit("/", 1)
        if previous != old_incremental:
            raise ValueError("baseline boot fingerprint and incremental do not match")
        parts[1] = release_id + "/" + incremental
        updates[fingerprint_key] = ":".join(parts)
    # AOSP derives a missing fingerprint from the partition build properties,
    # including version.incremental. Preserve that representation if absent.
    lines = text.splitlines(keepends=True)
    for i, line in enumerate(lines):
        key = line.partition("=")[0]
        if key in updates:
            lines[i] = f"{key}={updates.pop(key)}\n"
    if updates:
        raise ValueError(f"missing boot build properties: {', '.join(updates)}")
    print(f"BOOT BUILD TIMESTAMP: {old_timestamp} -> {timestamp}")
    print(f"BOOT BUILD INCREMENTAL: {old_incremental} -> {incremental}")
    if fingerprint_key in props:
        print(f"BOOT BUILD FINGERPRINT: {parts[0]}:{parts[1]}:{parts[2]}")
    return "".join(lines).encode("utf-8")


def update_ramdisk(ramdisk, timestamp):
    """Patch the gzip/newc archive in place logically, preserving all other entries."""
    archive = gzip.decompress(ramdisk)
    pos = 0
    replacement = None
    while pos + 110 <= len(archive):
        header = archive[pos:pos + 110]
        if header[:6] != b"070701":
            raise ValueError("expected Android newc ramdisk")
        size = int(header[54:62], 16)
        name_size = int(header[94:102], 16)
        name = archive[pos + 110:pos + 110 + name_size].rstrip(b"\0")
        start = aligned(pos + 110 + name_size, 4)
        end = aligned(start + size, 4)
        if end > len(archive):
            raise ValueError("truncated ramdisk entry")
        if name == b"TRAILER!!!":
            break
        if name.removeprefix(b"./") == BOOT_PROP:
            if replacement is not None:
                raise ValueError("duplicate boot build.prop")
            prop = update_boot_props(archive[start:start + size], timestamp)
            new_header = header[:54] + f"{len(prop):08x}".encode("ascii") + header[62:]
            replacement = (pos, end, new_header + archive[pos + 110:start]
                           + prop + b"\0" * (aligned(len(prop), 4) - len(prop)))
        pos = end
    if replacement is None:
        raise ValueError("boot ramdisk build.prop not found")
    start, end, entry = replacement
    return gzip.compress(archive[:start] + entry + archive[end:], mtime=0), prop


def make_boot(tool, fields, kernel, tmp, name):
    k = tmp / f"{name}.kernel"
    ramdisk = tmp / "ramdisk"
    second = tmp / "second"
    output = tmp / f"{name}.img"
    k.write_bytes(kernel)
    ramdisk.write_bytes(fields["ramdisk"])
    second.write_bytes(fields["second"])
    cmd = [str(tool), "--kernel", str(k), "--ramdisk", str(ramdisk),
           "--second", str(second), "--cmdline", fields["cmdline"],
           "--header_version", "2", "--pagesize", str(fields["page"]),
           "--os_version", fields["version"],
           "--os_patch_level", fields["patch"], "--output", str(output)]
    if fields["board"]:
        cmd += ["--board", fields["board"]]
    subprocess.run(cmd, check=True)
    return output.read_bytes()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--baseline", type=Path, required=True)
    p.add_argument("--kernel", type=Path, required=True)
    p.add_argument("--build-timestamp", type=int, required=True)
    p.add_argument("--mkbootimg", type=Path, required=True)
    p.add_argument("--output-boot", type=Path, required=True)
    p.add_argument("--output-target-files", type=Path, required=True)
    args = p.parse_args()
    for f in (args.baseline, args.kernel, args.mkbootimg):
        if not f.is_file():
            p.error(f"missing input: {f}")
    for f in (args.output_boot, args.output_target_files):
        if f.exists():
            p.error(f"refusing to overwrite: {f}")
    with zipfile.ZipFile(args.baseline) as src:
        reference = src.read("IMAGES/boot.img")
    if sha(reference) != BOOT_SHA:
        raise ValueError("baseline boot is not the BOARD-qualified image")
    fields = unpack_boot(reference)
    args.output_boot.parent.mkdir(parents=True, exist_ok=True)
    args.output_target_files.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="opi5u-repack-") as temp:
        tmp = Path(temp)
        reproduced = make_boot(args.mkbootimg, fields, fields["kernel"], tmp, "reference")
        if reproduced != reference:
            raise ValueError(f"repacking reference boot changed bytes: {sha(reproduced)} != {BOOT_SHA}")
        fields["ramdisk"], build_prop = update_ramdisk(fields["ramdisk"], args.build_timestamp)
        updated = make_boot(args.mkbootimg, fields, args.kernel.read_bytes(), tmp, "new")
    if len(updated) > BOOT_MAX:
        raise ValueError(f"new boot image exceeds {BOOT_MAX} bytes")
    # Preserve ROM identity and other OTA metadata. Update only boot content.
    with zipfile.ZipFile(args.baseline) as src, zipfile.ZipFile(args.output_target_files, "w", allowZip64=True) as dst:
        for item in src.infolist():
            if item.filename == "IMAGES/boot.img":
                data = updated
            elif item.filename == "BOOT/RAMDISK/" + BOOT_PROP.decode():
                data = build_prop
            else:
                data = src.read(item.filename)
            dst.writestr(item, data)
    args.output_boot.write_bytes(updated)
    print(f"REFERENCE BOOT REPRODUCTION PASS: {BOOT_SHA}")
    print(f"NEW BOOT SHA256: {sha(updated)} ({len(updated)} bytes)")
    print(f"UPDATED TARGET-FILES: {args.output_target_files}")


if __name__ == "__main__":
    main()
