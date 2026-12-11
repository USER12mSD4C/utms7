#!/bin/bash
# Build the X11 session disk image used by `umk run-xorg`.
#
# Stages the host's Xorg server, its modules, a window manager and a few
# clients into an ext4 image the guest mounts at /xorg.  Everything is
# read from the host installation; no root privileges are needed
# (mke2fs -d populates the image directly).
#
# Usage: tools/mkxorg.sh [output-image]   (default: build/xorgdisk.img)
set -e

OUT=${1:-build/xorgdisk.img}
IMGSZ_MB=256
TMP=$(mktemp -d)
R=$TMP/root
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$R"/{bin,lib,usr/share}
mkdir -p "$R/usr/share/fonts"

XORG=$(command -v Xorg || echo /usr/bin/Xorg)
if [ ! -x "$XORG" ]; then
    echo "mkxorg: Xorg not found" >&2
    exit 1
fi
cp "$XORG" "$R/bin/Xorg"

# Server helpers, window manager and clients (skip what is missing).
for b in xkbcomp xset xprop dwm xmessage xterm twm openbox icewm; do
    if command -v "$b" >/dev/null 2>&1; then cp "$(command -v "$b")" "$R/bin/$b"; fi
done
chmod +x "$R/bin/"*

# Server modules (drivers, extensions, input drivers).
MODDIR=$(dirname "$XORG")/../lib64/xorg/modules
for d in /usr/lib64/xorg/modules /usr/lib/xorg/modules /usr/lib64/X11/xorg/modules; do
    if [ -d "$d" ]; then MODDIR=$d; break; fi
done
if [ -d "$MODDIR" ]; then cp -a "$MODDIR" "$R/modules"; fi

collect_libs() {
    ldd "$1" 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i ~ /^\//) print $i}'
}
{
    for o in "$R/bin/"* $(find "$R/modules" -name '*.so' 2>/dev/null); do
        collect_libs "$o"
    done
} | sort -u | while read -r lib; do
    [ -e "$lib" ] || continue
    cp -L "$lib" "$R/lib/" || true
done
cp -L /lib64/ld-linux-x86-64.so.2 "$R/lib/" 2>/dev/null || \
    cp -L /lib/ld-linux-x86-64.so.2 "$R/lib/" 2>/dev/null || true

# Keyboard maps: dereference symlinks so the guest tree is real.
for k in /usr/share/X11/xkb /usr/share/xkeyboard-config-2; do
    if [ -d "$k" ]; then cp -aL "$k" "$R/usr/share/xkeyboard-config-2"; break; fi
done
for f in /usr/share/fonts/misc /usr/share/fonts/X11/misc; do
    if [ -d "$f" ]; then cp -a "$f" "$R/usr/share/fonts/misc"; break; fi
done
# Xft fonts for dwm and fontconfig configuration
mkdir -p "$R/etc" "$R/usr/share/fonts/truetype"
if [ -d /etc/fonts ]; then cp -a /etc/fonts "$R/etc/"; fi
for f in /usr/share/fonts/nerdfonts/*Mono-Regular.ttf /usr/share/fonts/dejavu/*Mono*.ttf /usr/share/fonts/truetype/*/*Mono*.ttf; do
    [ -f "$f" ] && cp -a "$f" "$R/usr/share/fonts/truetype/" 2>/dev/null || true
done
mkdir -p "$R/var/cache/fontconfig"

# Terminfo entries: data files, not covered by ldd(lib) collection above.
# xterm needs one of these to open its terminal; stage a minimal set.
# NOTE: these land under /xorg/usr/share/terminfo in the guest, so the
# session starter still needs to expose them (symlink or TERMINFO env).
for t in xterm xterm-256color screen screen-256color linux vt100 dumb ansi; do
    for d in /usr/share/terminfo /lib/terminfo /etc/terminfo; do
        f="$d/${t:0:1}/$t"
        if [ -f "$f" ]; then
            mkdir -p "$R/usr/share/terminfo/${t:0:1}"
            cp -L "$f" "$R/usr/share/terminfo/${t:0:1}/$t" 2>/dev/null || true
            break
        fi
    done
done

cat > "$R/xorg.conf" <<'EOF'
Section "ServerFlags"
    Option "AutoAddDevices" "false"
    Option "AutoEnableDevices" "false"
    Option "DontVTSwitch" "true"
    Option "AllowEmptyInput" "true"
EndSection

Section "Files"
    ModulePath "/xorg/modules"
    FontPath "/xorg/usr/share/fonts/misc"
    FontPath "/xorg/usr/share/fonts/truetype"
EndSection

Section "Module"
    Disable "glx"
    Disable "dri"
    Disable "dri2"
    Disable "dri3"
    Disable "dbe"
EndSection

Section "Device"
    Identifier "gpu0"
    Driver "modesetting"
EndSection

# inputtest is a synthetic driver: it blocks in accept() until a control
# client connects (init provides one) and then injects no events.
Section "InputDevice"
    Identifier "kbd0"
    Driver "inputtest"
    Option "DeviceType" "Keyboard"
    Option "SocketPath" "/tmp/it-kbd.sock"
EndSection

Section "InputDevice"
    Identifier "ptr0"
    Driver "inputtest"
    Option "DeviceType" "Pointer"
    Option "SocketPath" "/tmp/it-ptr.sock"
EndSection

Section "Monitor"
    Identifier "mon0"
    HorizSync 31.5-48.5
    VertRefresh 50-70
EndSection

Section "Screen"
    Identifier "scr0"
    Device "gpu0"
    Monitor "mon0"
    DefaultDepth 24
    SubSection "Display"
        Depth 24
        Modes "1024x768"
    EndSubSection
EndSection

Section "ServerLayout"
    Identifier "lay0"
    Screen "scr0"
    InputDevice "kbd0" "CoreKeyboard"
    InputDevice "ptr0" "CorePointer"
EndSection
EOF

mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
dd if=/dev/zero of="$OUT" bs=1M count="$IMGSZ_MB" status=none
mke2fs -q -t ext4 -F -d "$R" "$OUT"
echo "mkxorg: $OUT ($(du -sh "$R" | cut -f1) staged)"
