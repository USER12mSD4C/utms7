#!/bin/bash
# Flash a UTMS7 image to a USB stick, safely:
#  - picks a USB device by transport + size (never internal SATA/NVMe)
#  - PROBES writability at several offsets before flashing: reported
#    capacity means nothing (dying sticks report 8GB but refuse writes
#    after a few MiB - the classic dd ENOSPC trap). Bad sticks are
#    skipped automatically; with one stick the verdict says so plainly.
#  - unmounts the stick's partitions, writes, readback-verifies sha256.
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

# Probing/writing needs root; dry-run does not.
if [ "$DRY" -eq 0 ] && [ "$(id -u)" -ne 0 ]; then exec sudo "$0" "$@"; fi

CANDS=()
while read -r name tran size; do
    [ "$tran" = "usb" ] || continue
    model=$(lsblk -dn -o MODEL "/dev/$name" 2>/dev/null | sed 's/^ *//;s/ *$//' || true)
    CANDS+=("$name|$size|$model")
done < <(lsblk -dnb -o NAME,TRAN,SIZE 2>/dev/null || true)

if [ ${#CANDS[@]} -eq 0 ]; then
    echo "flash: no USB block devices found. lsblk says:" >&2
    lsblk -o NAME,SIZE,TRAN,RM,MODEL,MOUNTPOINTS >&2
    echo "flash: is the stick plugged in?" >&2
    exit 2
fi

echo "flash: USB candidates:"
for c in "${CANDS[@]}"; do echo "  /dev/${c%%|*}  size=${c#*|} model=${c##*|}"; done

# Write-probe: 4KiB magic at offset 0, 16MiB, 256MiB and near image end.
# Returns 0 healthy, 1 = write refused (with cap hint), 2 = readback mismatch.
probe_device() {
    local dev=/dev/$1 magic="UTMSFLASHPR0BE!"
    local offs=(0 16777216 268435456)
    local last=$(( (ISIZE / 4096 - 1) * 4096 ))
    offs+=("$last")
    for off in "${offs[@]}"; do
        [ "$off" -ge "$2" ] && continue
        printf '%s' "$magic" | dd of="$dev" bs=4096 seek=$((off / 4096)) count=1 conv=fsync status=none 2>/dev/null || return 1
        local got
        got=$(dd if="$dev" bs=4096 skip=$((off / 4096)) count=1 status=none 2>/dev/null | head -c 16 || true)
        [ "$got" = "$magic" ] || return 2
    done
    return 0
}

pick=""
for c in "${CANDS[@]}"; do
    dev=${c%%|*}; rest=${c#*|}; size=${rest%%|*}
    if [ -n "$DEVARG" ] && [ "$dev" != "${DEVARG#/dev/}" ]; then continue; fi
    if [ "$size" -lt "$ISIZE" ]; then
        echo "flash: /dev/$dev too small (${size} < ${ISIZE} bytes) - skipping"
        continue
    fi
    if [ "$DRY" -eq 1 ]; then
        pick="$c"; break
    fi
    # unmount partitions before probing
    for p in $(lsblk -dn -o NAME "/dev/$dev" 2>/dev/null | tail -n +2); do
        mp=$(lsblk -dn -o MOUNTPOINTS "/dev/$p" 2>/dev/null | awk '{print $1}' || true)
        if [ -n "${mp:-}" ]; then
            echo "flash: unmounting /dev/$p ($mp)"
            umount "/dev/$p" || { echo "flash: umount of /dev/$p failed (busy?) - close programs using the stick" >&2; exit 2; }
        fi
    done
    echo "flash: probing /dev/$dev writability..."
    if probe_device "$dev" "$size"; then
        pick="$c"; break
    else
        rc=$?
        if [ "$rc" -eq 1 ]; then
            echo "flash: /dev/$dev REFUSES writes beyond a few MiB despite reporting ${size} bytes - failing flash, skip it (replace the stick)" >&2
        else
            echo "flash: /dev/$dev write-probe readback mismatch - failing flash, skip it" >&2
        fi
        dmesg 2>/dev/null | tail -5 | sed 's/^/flash: dmesg: /' >&2 || true
        if [ -n "$DEVARG" ]; then exit 2; fi
        continue
    fi
done

if [ -z "$pick" ]; then
    echo "flash: no usable USB stick found (all too small, absent, or refusing writes)." >&2
    echo "flash: try: another stick, another port (USB2 ports often revive picky controllers), or reseat." >&2
    exit 2
fi

DEV=${pick%%|*}
rest=${pick#*|}; DSIZE=${rest%%|*}
echo "flash: selected /dev/$DEV (${DSIZE} bytes)"

# Shadow-file guard: a dd run while the stick was absent creates a
# REGULAR FILE at /dev/sdX inside the /dev tmpfs (often capped at
# 10MiB). It shadows the real block device: lsblk still shows the
# stick's true size from sysfs, but open() hits the tmpfs file and
# writes die with ENOSPC at exactly the tmpfs limit (10MiB), even
# with the stick inserted, until the file is removed / reboot.
# A real block device is never a regular file, so removing it and
# letting udev recreate the node is safe and permanent.
if [ -e "/dev/$DEV" ]; then
    FTYPE=$(stat -c %F "/dev/$DEV" 2>/dev/null || echo missing)
    if [ "$FTYPE" != "block special file" ]; then
        echo "flash: /dev/$DEV is a '$FTYPE', not a block device - shadow file from a dd run while the stick was absent!" >&2
        if [ "$FTYPE" = "regular file" ]; then
            if [ "$DRY" -eq 1 ]; then
                echo "flash: dry-run: would remove the shadow file and let udev recreate /dev/$DEV" >&2
                exit 2
            fi
            echo "flash: removing the shadow file so udev can recreate the real device node..."
            rm -f "/dev/$DEV"
            udevadm trigger 2>/dev/null || true
            for i in 1 2 3 4 5 6 7 8 9 10; do
                [ "$(stat -c %F "/dev/$DEV" 2>/dev/null || echo missing)" = "block special file" ] && break
                sleep 0.5
            done
            FTYPE=$(stat -c %F "/dev/$DEV" 2>/dev/null || echo missing)
        fi
        if [ "$FTYPE" != "block special file" ]; then
            echo "flash: /dev/$DEV still not a block device ($FTYPE) - replug the stick (or reboot) and retry" >&2
            exit 2
        fi
        echo "flash: /dev/$DEV is a block device again"
    fi
fi

if [ "$DRY" -eq 1 ]; then
    echo "flash: dry run OK - would flash /dev/$DEV (probe skipped in dry-run)"
    exit 0
fi

echo "flash: writing $IMG -> /dev/$DEV ..."
if ! dd if="$IMG" of="/dev/$DEV" bs=4M status=progress conv=fsync; then
    echo "flash: write failed partway - stick may have died mid-flash; re-running will re-probe" >&2
    exit 1
fi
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
