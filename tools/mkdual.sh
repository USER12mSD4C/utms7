#!/bin/bash
# Build a single-stick bootable UTMS7+Xorg image: GPT with ESP (FAT32,
# GRUB EFI + kernel + modules from iso/) and an ext4 data partition
# holding the Xorg tree (build/xorgdisk.img). One dd writes the
# whole stick; boot it via UEFI (F12 -> UEFI USB).
# Usage: tools/mkdual.sh [out.img] [esp_mb]
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=${1:-utms-xorg-dual.img}
ESP_MB=${2:-256}
XORG_IMG=${3:-build/xorgdisk.img}
SECTOR=512
PART1_START=2048
TOTAL_MB=$(( ESP_MB + 300 + 16 ))
echo "mkdual: $OUT (${TOTAL_MB} MiB), ESP ${ESP_MB} MiB, data $XORG_IMG"
[ -f iso/boot/kernel.bin ] || { echo "mkdual: iso/ tree missing - run umk iso first" >&2; exit 1; }
[ -f "$XORG_IMG" ] || { echo "mkdual: $XORG_IMG missing - run tools/mkxorg.sh first" >&2; exit 1; }
rm -f "$OUT"
dd if=/dev/zero of="$OUT" bs=1M count="$TOTAL_MB" status=none
P2_START=$(( PART1_START + ESP_MB * 2048 ))
P2_END=$(( P2_START + 256 * 2048 ))
sfdisk "$OUT" <<TABLE
label: gpt
unit: sectors
start=$PART1_START, size=$((ESP_MB * 2048)), type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="UTMS7-EFI"
start=$P2_START, size=$((256 * 2048)), type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="UTMS7-XORG"
TABLE
ESP_IMG=/tmp/esp$$.img
dd if=/dev/zero of="$ESP_IMG" bs=1M count="$ESP_MB" status=none
mformat -i "$ESP_IMG" -F ::
mmd -i "$ESP_IMG" ::/EFI ::/EFI/BOOT ::/boot ::/boot/grub ::/modules
grub-mkimage -O x86_64-efi -o /tmp/grubx64.efi -p "/boot/grub" multiboot2 fat part_gpt ext2 normal configfile search elf linux 2>/dev/null
mcopy -i "$ESP_IMG" /tmp/grubx64.efi ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$ESP_IMG" iso/boot/kernel.bin ::/boot/kernel.bin
[ -f iso/boot/kernel.bin.sig ] && mcopy -i "$ESP_IMG" iso/boot/kernel.bin.sig ::/boot/kernel.bin.sig || true
mcopy -i "$ESP_IMG" iso/boot/grub/grub.cfg ::/boot/grub/grub.cfg
mcopy -s -i "$ESP_IMG" iso/modules/* ::/modules/
# Xorg tree tarball module: lets init populate /xorg from RAM even when
# no USB storage driver can see the stick (e.g. EHCI-only controllers).
if [ -f "$XORG_IMG" ]; then
    XORG_TAR=$(mktemp /tmp/xorg-tar.XXXXXX.tar)
    XORG_ROOT=$(mktemp -d /tmp/xorg-root.XXXXXX)
    debugfs -R "rdump / $XORG_ROOT" "$XORG_IMG" >/dev/null 2>&1 || true
    tar -cf "$XORG_TAR" -C "$XORG_ROOT" . 2>/dev/null || true
    if [ -s "$XORG_TAR" ]; then
        mcopy -o -i "$ESP_IMG" "$XORG_TAR" ::/modules/xorg.tar
        mcopy -i "$ESP_IMG" ::/boot/grub/grub.cfg /tmp/grub-cfg.$$.tmp
        grep -q "xorg.tar" /tmp/grub-cfg.$$.tmp || sed -i '/^    boot$/i\    module2 /modules/xorg.tar xorg.tar' /tmp/grub-cfg.$$.tmp
        mcopy -o -i "$ESP_IMG" /tmp/grub-cfg.$$.tmp ::/boot/grub/grub.cfg
        rm -f /tmp/grub-cfg.$$.tmp
        echo "mkdual: xorg.tar ($(stat -c%s "$XORG_TAR") bytes) module added"
    fi
    rm -rf "$XORG_ROOT" "$XORG_TAR"
fi
dd if="$ESP_IMG" of="$OUT" bs=512 seek=$PART1_START conv=notrunc status=none
rm -f "$ESP_IMG"
dd if="$XORG_IMG" of="$OUT" bs=512 seek=$P2_START conv=notrunc status=none
echo "mkdual: done -> $OUT"
echo "  flash: sudo tools/flash.sh $OUT   (or: sudo dd if=$OUT of=/dev/sdX bs=4M status=progress conv=fsync)"
echo "  boot the stick via UEFI (F12 -> UEFI: USB)"
