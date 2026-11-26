#!/usr/bin/env python3
import curses, os, sys, json

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONFIG_PATH = os.path.join(ROOT, '.config')
CONFIG_H = os.path.join(ROOT, 'include', 'config.h')

OPTIONS = [
    ("Kernel features", None),
    ("CONFIG_AI_SYSCALLS", "AI/math fast-path syscalls (uSYS_sort_*, uSYS_ai_*)", True),
    ("CONFIG_PROCFS", "procfs (/proc)", True),
    ("CONFIG_DEVFS", "devfs (/dev)", True),
    ("Drivers - Graphics", None),
    ("CONFIG_DRM", "DRM/KMS core", True),
    ("CONFIG_I915", "Intel i915 Gen6 (T420/HD3000)", True),
    ("CONFIG_AMDGPU", "AMD GPU (Polaris/RX570 master)", True),
    ("CONFIG_AMDGPU_PROBE", "AMDGPU safe PCI/MMIO identity probe", True),
    ("CONFIG_AMDGPU_DIAG", "AMDGPU diag (/proc, verbose identity)", True),
    ("CONFIG_AMDGPU_FIRMWARE", "AMDGPU firmware loader/validation", False),
    ("CONFIG_AMDGPU_GMC", "AMDGPU GMC/VRAM/GTT foundation", False),
    ("CONFIG_AMDGPU_GEM_VRAM", "AMDGPU GEM VRAM/GTT backing", False),
    ("CONFIG_AMDGPU_SDMA", "AMDGPU SDMA ring skeleton", False),
    ("CONFIG_AMDGPU_COMPUTE", "AMDGPU compute ring/AI ABI stubs", False),
    ("CONFIG_NOUVEAU", "Nouveau/NVIDIA (GTX 1050 Ti skeleton, untested)", True),
    ("Drivers - Input", None),
    ("CONFIG_PS2_KEYBOARD", "PS/2 keyboard", True),
    ("CONFIG_PS2_MOUSE", "PS/2 mouse", True),
    ("CONFIG_EVDEV", "evdev (/dev/input/event*)", True),
    ("Drivers - Storage", None),
    ("CONFIG_AHCI", "AHCI/SATA", True),
    ("CONFIG_UDISK", "UDISK/USB storage", True),
    ("Drivers - Net", None),
    ("CONFIG_NET", "Network stack support", True),
    ("CONFIG_E1000", "Intel e1000 NIC", True),
    ("CONFIG_RTL8139", "Realtek RTL8139 NIC", True),
    ("Filesystems", None),
    ("CONFIG_UFS", "UFS filesystem", True),
    ("CONFIG_FAT", "FAT filesystem", True),
    ("CONFIG_EXT4", "ext4 filesystem (read)", True),
    ("Debug/Diag", None),
    ("CONFIG_I915_DIAG", "i915/DRM diag (/dev/i915_diag, /proc/i915_diag)", True),
    ("CONFIG_SERIAL_LOG", "Serial port logging", True),
]

def load_config():
    vals = {}
    for o in OPTIONS:
        if o[1] is not None:
            vals[o[0]] = o[2]
    if os.path.exists(CONFIG_PATH):
        for line in open(CONFIG_PATH):
            line=line.strip()
            if not line or line.startswith('#'): continue
            if '=' in line:
                k,v = line.split('=',1)
                k=k.strip(); v=v.strip()
                if k in vals:
                    vals[k] = v in ('y','Y','1','true','True')
    return vals

def save_config(vals):
    with open(CONFIG_PATH,'w') as f:
        f.write('# UTMS7 kernel configuration\n')
        for o in OPTIONS:
            if o[1] is None:
                f.write(f'\n# {o[0]}\n')
            else:
                f.write(f'{o[0]}={"y" if vals.get(o[0], o[2]) else "n"}\n')
    os.makedirs(os.path.dirname(CONFIG_H), exist_ok=True)
    with open(CONFIG_H,'w') as f:
        f.write('/* Generated from .config - do not edit manually */\n')
        f.write('#ifndef UTMS_CONFIG_H\n#define UTMS_CONFIG_H\n\n')
        for o in OPTIONS:
            if o[1] is None:
                f.write(f'\n/* {o[0]} */\n')
            else:
                v = vals.get(o[0], o[2])
                if v:
                    f.write(f'#define {o[0]} 1\n')
                else:
                    f.write(f'/* #undef {o[0]} */\n')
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
        title = " UTMS7 menuconfig (arrows/jk: move, space/enter: toggle, s: save, q: quit) "
        stdscr.addnstr(0, 0, title.ljust(w), w-1, curses.color_pair(1)|curses.A_BOLD)
        row = 2
        for idx,o in enumerate(items):
            if row >= h-2: break
            if o[1] is None:
                stdscr.addnstr(row, 2, f"--- {o[0]} ---", w-4, curses.A_BOLD|curses.color_pair(3))
            else:
                sel = selectable[pos] == idx
                mark = '[*]' if vals.get(o[0], o[2]) else '[ ]'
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
            vals[o[0]] = not vals.get(o[0], o[2])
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
