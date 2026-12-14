#!/bin/bash
# Flash a UTMS7 image to a USB stick, safely:
#  - picks the device by USB transport + size (never internal SATA/NVMe)
#  - refuses devices smaller than the image (the classic dd ENOSPC trap)
#  - unmounts the stick's partitions before writing
#  - readback-verifies the full image hash after writing
# Usage: tools/flash.sh [image] [device]     e.g. tools/flash.sh utms-xorg-dual.img sdb
#        tools/flash.sh --dry-run            list candidates, write nothing
set -euo pipefail

DRY=0
IMG=""
DEVARG=""
for a in "$@"; do
    case "$a" in
        --dry-run) DRY=1 ;;
        *) if [ -z "$IMG" ]; then IMG="$a"; elif [ -z "$DEVARG" ]; then DEVARG="$a"; else echo "flash: too many arguments" >&2; exit 2; fi ;;
    esac
done
IMG=${IMG:-utms-xorg-dual.img}
[ -f "$IMG" ] || { echo "flash: image '$IMG' not found (run from repo root or pass a path)" >&2; exit 2; }
ISIZE=$(stat -c%s "$IMG")
ISHA=$(sha256sum "$IMG" | cut -d' ' -f1)

echo "flash: image $IMG (${ISIZE} bytes, sha256 ${ISHA:0:16}...)"

# Collect USB candidates: name, size-bytes, model
CANDS=()
while read -r name tran size; do
    [ "$tran" = "usb" ] || continue
    model=$(lsblk -dn -o MODEL "/dev/$name" 2>/dev/null | sed 's/^ *//;s/ *$//' || true)
    CANDS+=("$name|$size|$model")
done < <(lsblk -dnb -o NAME,TRAN,SIZE 2>/dev/null || true)

if [ ${#CANDS[@]} -eq 0 ]; then
    echo "flash: no USB block devices found. lsblk says:" >&2
    lsblk -o NAME,SIZE,TRAN,RM,MODEL,MOUNTPOINTS >&2
    echo "flash: is the stick plugged in? (a device reporting a tiny size, e.g. ~10MiB, is failing - try another port/stick)" >&2
    exit 2
fi

echo "flash: USB candidates:"
for c in "${CANDS[@]}"; do echo "  /dev/${c%%|*}  size=${c#*|}" | cut -c1-120; done

pick=""
if [ -n "$DEVARG" ]; then
    dev=${DEVARG#/dev/}
    for c in "${CANDS[@]}"; do
        if [ "${c%%|*}" = "$dev" ]; then pick="$c"; break; fi
    done
    if [ -z "$pick" ]; then
        echo "flash: '$DEVARG' is not a USB candidate - refusing (internal disks are never flashed)" >&2
        exit 2
    fi
elif [ ${#CANDS[@]} -eq 1 ]; then
    pick=${CANDS[0]}
else
    echo "flash: multiple USB devices - pass the device name explicitly, e.g. tools/flash.sh $IMG ${CANDS[0]%%|*}" >&2
    exit 2
fi

DEV=${pick%%|*}
rest=${pick#*|}
DSIZE=${rest%%|*}
echo "flash: selected /dev/$DEV (${DSIZE} bytes)"

if [ "$DSIZE" -lt "$ISIZE" ]; then
    echo "flash: REFUSING: device is ${DSIZE} bytes but image needs ${ISIZE} bytes." >&2
    echo "flash: this is the dd 'No space left on device' trap - the stick reports a tiny capacity (failing flash?). Try another stick/port." >&2
    exit 2
fi

if [ "$DRY" -eq 1 ]; then
    echo "flash: dry run OK - would flash /dev/$DEV"
    exit 0
fi

[ "$(id -u)" -eq 0 ] || exec sudo "$0" "$IMG" "$DEV"

# Unmount any mounted partitions of the stick
for p in $(lsblk -dn -o NAME,MOUNTPOINTS "/dev/$DEV" 2>/dev/null | awk '{print $1}'); do
    mp=$(lsblk -dn -o MOUNTPOINTS "/dev/$p" 2>/dev/null | awk '{print $1}')
    if [ -n "$mp" ]; then
        echo "flash: unmounting /dev/$p ($mp)"
        umount "/dev/$p" || { echo "flash: umount of /dev/$p failed (busy?) - close programs using the stick" >&2; exit 2; }
    fi
done

echo "flash: writing $IMG -> /dev/$DEV ..."
dd if="$IMG" of="/dev/$DEV" bs=4M status=progress conv=fsync
sync
echo "flash: verifying (readback hash, may take a minute on slow sticks)..."
VSHA=$(dd if="/dev/$DEV" bs=1M count=$(( (ISIZE + 1048575) / 1048576 )) status=none 2>/dev/null | head -c "$ISIZE" | sha256sum | cut -d' ' -f1)
if [ "$VSHA" = "$ISHA" ]; then
    echo "flash: VERIFIED OK (sha256 ${VSHA:0:16}...)"
    echo "flash: boot the stick via UEFI (F12 -> UEFI: USB)"
else
    echo "flash: VERIFY FAILED - image $ISHA vs device $VSHA. Reflash or replace the stick." >&2
    exit 1
fi
