#!/usr/bin/env python3
import curses, os, sys, json

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONFIG_PATH = os.path.join(ROOT, '.config')
CONFIG_H = os.path.join(ROOT, 'include', 'config.h')

# (section, name, prompt, kind, default) kind: bool|tristate
OPTIONS = [
    ("Kernel features", None, None, None),
    ("CONFIG_AI_SYSCALLS", "AI/math fast-path syscalls (uSYS_sort_*, uSYS_ai_*)", "bool", "y"),
    ("CONFIG_PROCFS", "procfs (/proc)", "tristate", "y"),
    ("CONFIG_DEVFS", "devfs (/dev)", "tristate", "y"),
    ("Drivers - Graphics", None, None, None),
    ("CONFIG_DRM", "DRM/KMS core", "tristate", "y"),
    ("CONFIG_I915", "Intel i915 Gen6 (T420/HD3000)", "tristate", "y"),
    ("CONFIG_AMDGPU", "AMD GPU (Polaris/RX570 master)", "tristate", "y"),
    ("CONFIG_NOUVEAU", "Nouveau/NVIDIA (GTX 1050 Ti skeleton, untested)", "tristate", "n"),
    ("Drivers - Input", None, None, None),
    ("CONFIG_PS2_KEYBOARD", "PS/2 keyboard", "tristate", "y"),
    ("CONFIG_PS2_MOUSE", "PS/2 mouse", "tristate", "y"),
    ("CONFIG_EVDEV", "evdev (/dev/input/event*)", "tristate", "y"),
    ("Drivers - Storage", None, None, None),
    ("CONFIG_AHCI", "AHCI/SATA", "tristate", "y"),
    ("CONFIG_UDISK", "UDISK/USB storage", "tristate", "y"),
    ("Drivers - USB", None, None, None),
    ("CONFIG_USB", "USB core", "tristate", "y"),
    ("CONFIG_USB_XHCI", "xHCI", "tristate", "y"),
    ("CONFIG_USB_EHCI", "EHCI", "tristate", "y"),
    ("Drivers - Sound", None, None, None),
    ("CONFIG_SOUND", "Sound core", "tristate", "y"),
    ("CONFIG_HDA", "Intel HD Audio", "tristate", "y"),
    ("Drivers - Net", None, None, None),
    ("CONFIG_NET", "Network stack support", "tristate", "y"),
    ("CONFIG_E1000", "Intel e1000 NIC", "tristate", "y"),
    ("CONFIG_RTL8139", "Realtek RTL8139 NIC", "tristate", "y"),
    ("Filesystems", None, None, None),
    ("CONFIG_UFS", "UFS filesystem", "tristate", "y"),
    ("CONFIG_FAT", "FAT filesystem", "tristate", "y"),
    ("CONFIG_EXT4", "ext4 filesystem (read)", "tristate", "y"),
    ("Debug/Diag", None, None, None),
    ("CONFIG_I915_DIAG", "i915/DRM diag (/dev/i915_diag, /proc/i915_diag)", "bool", "y"),
    ("CONFIG_SERIAL_LOG", "Serial port logging", "bool", "y"),
    ("Hardware bringup", None, None, None),
    ("CONFIG_I915_MMIO_READONLY", "i915 MMIO read-only snapshot (safe probe)", "bool", "y"),
    ("CONFIG_I915_HW_BRINGUP", "i915 hardware bringup (BIOS scanout swap)", "bool", "n"),
    ("CONFIG_AMDGPU_HW_BRINGUP", "amdgpu hardware bringup (risky)", "bool", "n"),
    ("CONFIG_AMDGPU_PROBE", "amdgpu probe (read-only identity snapshot)", "bool", "n"),
    ("CONFIG_I915_MODESET", "i915 gen6 full modeset (experimental, unvalidated)", "bool", "n"),
    ("CONFIG_AMDGPU_MODESET", "amdgpu DCE11 BIOS-scanout swap (experimental)", "bool", "n"),
]

def load_config():
    vals = {}
    for o in OPTIONS:
        if o[1] is not None:
            vals[o[0]] = o[3]
    if os.path.exists(CONFIG_PATH):
        for line in open(CONFIG_PATH):
            line=line.strip()
            if not line or line.startswith('#'): continue
            if '=' in line:
                k,v = line.split('=',1)
                k=k.strip(); v=v.strip()
                if k in vals:
                    if v in ('y','m','n','w'): vals[k]=v
                    elif v in ('1','true','True'): vals[k]='y'
                    elif v in ('0','false','False'): vals[k]='n'
    return vals

def save_config(vals):
    with open(CONFIG_PATH,'w') as f:
        f.write('# UTMS7 kernel configuration\n# y=builtin, m=module(.ko), w=wexp module, n=disabled\n')
        for o in OPTIONS:
            if o[1] is None:
                f.write(f'\n# {o[0]}\n')
            else:
                f.write(f"{o[0]}={vals.get(o[0], o[3])}\n")
    os.makedirs(os.path.dirname(CONFIG_H), exist_ok=True)
    with open(CONFIG_H,'w') as f:
        f.write('/* Generated from .config - do not edit manually */\n')
        f.write('#ifndef UTMS_CONFIG_H\n#define UTMS_CONFIG_H\n\n')
        for o in OPTIONS:
            if o[1] is None:
                f.write(f'\n/* {o[0]} */\n')
            else:
                v = vals.get(o[0], o[3])
                if v == 'y':
                    f.write(f'#define {o[0]} 1\n#define {o[0]}_MODULE 0\n#define {o[0]}_WEXP 0\n')
                elif v == 'm':
                    f.write(f'/* #undef {o[0]} */\n#define {o[0]}_MODULE 1\n#define {o[0]}_WEXP 0\n')
                elif v == 'w':
                    f.write(f'/* #undef {o[0]} */\n#define {o[0]}_MODULE 0\n#define {o[0]}_WEXP 1\n')
                else:
                    f.write(f'/* #undef {o[0]} */\n#define {o[0]}_MODULE 0\n#define {o[0]}_WEXP 0\n')
        f.write('\n#endif\n')

def menu(stdscr):
    curses.curs_set(0)
    curses.start_color()
    curses.use_default_colors()
    curses.init_pair(1, curses.COLOR_BLACK, curses.COLOR_CYAN)
    curses.init_pair(2, curses.COLOR_GREEN, -1)
    curses.init_pair(3, curses.COLOR_YELLOW, -1)
    vals = load_config()
    items = [o for o in OPTIONS]
    selectable = [i for i,o in enumerate(items) if o[1] is not None]
    pos = 0
    while True:
        stdscr.erase()
        h,w = stdscr.getmaxyx()
        title = " UTMS7 menuconfig (arrows/jk:move space:cycle y/m/w/n s:save q:quit) "
        stdscr.addnstr(0, 0, title.ljust(w), w-1, curses.color_pair(1)|curses.A_BOLD)
        row = 2
        for idx,o in enumerate(items):
            if row >= h-2: break
            if o[1] is None:
                stdscr.addnstr(row, 2, f"--- {o[0]} ---", w-4, curses.A_BOLD|curses.color_pair(3))
            else:
                sel = selectable[pos] == idx
                v = vals.get(o[0], o[3])
                mark = {'y':'[*]','n':'[ ]','m':'[M]','w':'[W]'}.get(v,'[ ]')
                line = f" {mark} {o[0]:<22} {o[1]}"
                attr = curses.color_pair(1) if sel else 0
                stdscr.addnstr(row, 2, line, w-4, attr)
            row += 1
        stdscr.addnstr(h-1, 0, f" Config: {os.path.relpath(CONFIG_PATH, ROOT)}  Header: {os.path.relpath(CONFIG_H, ROOT)} ", w-1, curses.A_DIM)
        stdscr.refresh()
        ch = stdscr.getch()
        if ch in (ord('q'), 27):
            break
        if ch in (ord('s'),):
            save_config(vals)
            stdscr.addnstr(h-2, 2, "Saved.", w-4, curses.color_pair(2)|curses.A_BOLD)
            stdscr.refresh(); curses.napms(500)
        if ch in (curses.KEY_DOWN, ord('j')):
            pos = min(pos+1, len(selectable)-1)
        if ch in (curses.KEY_UP, ord('k')):
            pos = max(pos-1, 0)
        if ch in (ord(' '), ord('\n'), curses.KEY_ENTER, 10, 13):
            o = items[selectable[pos]]
            cur = vals.get(o[0], o[3])
            if o[2] == 'bool':
                vals[o[0]] = 'n' if cur == 'y' else 'y'
            else:
                order = ['n','y','m','w']
                vals[o[0]] = order[(order.index(cur)+1) % len(order)] if cur in order else 'y' 
    save_config(vals)

def main():
    if len(sys.argv) > 1 and sys.argv[1] == '--defconfig':
        vals = load_config()
        save_config(vals)
        print('wrote', CONFIG_PATH, CONFIG_H)
        return
    if len(sys.argv) > 1 and sys.argv[1] == '--check':
        vals = load_config()
        for k,v in vals.items():
            print(f'{k}={"y" if v else "n"}')
        return
    try:
        curses.wrapper(menu)
    except Exception as e:
        vals = load_config()
        save_config(vals)
        print('menuconfig fallback: wrote defaults; error:', e)

if __name__ == '__main__':
    main()
