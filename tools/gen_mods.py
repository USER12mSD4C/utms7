#!/usr/bin/env python3
import os
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
cfg={}
for line in open(os.path.join(ROOT,'.config')):
    line=line.strip()
    if not line or line.startswith('#') or '=' not in line: continue
    k,v=line.split('=',1); cfg[k.strip()]=v.strip()

# (CONFIG, src, obj, name, kind, init_guard)
# init_guard: macro name to define when built as module/wexp so init_table can skip builtin init
mods=[
 ('CONFIG_E1000','kernel/drivers/net/e1000.c','build/kernel/drivers/net/e1000.o','e1000','c',None),
 ('CONFIG_RTL8139','kernel/drivers/net/rtl8139.c','build/kernel/drivers/net/rtl8139.o','rtl8139','c',None),
 ('CONFIG_AHCI','kernel/drivers/storage/ahci.c','build/kernel/drivers/storage/ahci.o','ahci','c','INIT_SKIP_AHCI'),
 ('CONFIG_PS2_KEYBOARD','kernel/drivers/input/keyboard.c','build/kernel/drivers/input/keyboard.o','ps2kbd','c','INIT_SKIP_PS2_KEYBOARD'),
 ('CONFIG_PS2_MOUSE','kernel/drivers/input/mouse.c','build/kernel/drivers/input/mouse.o','ps2mouse','c','INIT_SKIP_PS2_MOUSE'),
 ('CONFIG_EVDEV','kernel/drivers/input/evdev.w','build/kernel/drivers/input/evdev.o','evdev','w','INIT_SKIP_EVDEV'),
 ('CONFIG_SOUND','kernel/drivers/sound/sound.c','build/kernel/drivers/sound/sound.o','sound','c','INIT_SKIP_SOUND'),
 ('CONFIG_HDA','kernel/drivers/sound/hda.w','build/kernel/drivers/sound/hda.o','hda','w','INIT_SKIP_HDA'),
 ('CONFIG_USB_XHCI','kernel/drivers/usb/xhci.c','build/kernel/drivers/usb/xhci.o','xhci','c','INIT_SKIP_USB_XHCI'),
 ('CONFIG_USB_EHCI','kernel/drivers/usb/ehci.w','build/kernel/drivers/usb/ehci.o','ehci','w','INIT_SKIP_USB_EHCI'),
]
ko=[]; wexp=[]; builtin_remove=[]; guards=[]
for conf,src,obj,name,kind,guard in mods:
    v=cfg.get(conf,'y')
    if v in ('m','w'):
        builtin_remove.append(obj)
        if guard: guards.append(guard)
        if v=='m': ko.append((name,obj))
        else: wexp.append((name,src))
print('MOD_KO = ' + ' '.join([f'modules/{n}.ko' for n,_ in ko]))
print('MOD_WEXP = ' + ' '.join([f'modules/{n}.wexp' for n,_ in wexp]))
print('BUILTIN_REMOVE = ' + ' '.join(builtin_remove))
print('INIT_GUARDS = ' + ' '.join(guards))
for name,obj in ko:
    print(f'modules/{name}.ko: {obj}')
    print(f'\tmkdir -p modules && cp {obj} modules/{name}.ko')
    print('eoc')
for name,src in wexp:
    print(f'modules/{name}.wexp: {src}')
    print(f'\tmkdir -p modules && /usr/bin/wand2c {src} -fw -o modules/{name}.wexp')
    print('eoc')
