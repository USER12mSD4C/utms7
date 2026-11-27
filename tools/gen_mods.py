#!/usr/bin/env python3
import os, sys
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
cfg={}
for line in open(os.path.join(ROOT,'.config')):
    line=line.strip()
    if not line or line.startswith('#') or '=' not in line: continue
    k,v=line.split('=',1); cfg[k.strip()]=v.strip()

# map: CONFIG -> (obj_src, obj_build, name, kind)
# kind: c_ko (compile c->ko obj), w_wexp (wand2c -fw)
mods=[
 ('CONFIG_E1000','kernel/drivers/net/e1000.c','build/kernel/drivers/net/e1000.o','e1000','c'),
 ('CONFIG_RTL8139','kernel/drivers/net/rtl8139.c','build/kernel/drivers/net/rtl8139.o','rtl8139','c'),
 ('CONFIG_AHCI','kernel/drivers/storage/ahci.c','build/kernel/drivers/storage/ahci.o','ahci','c'),
 ('CONFIG_PS2_KEYBOARD','kernel/drivers/input/keyboard.c','build/kernel/drivers/input/keyboard.o','ps2kbd','c'),
 ('CONFIG_PS2_MOUSE','kernel/drivers/input/mouse.c','build/kernel/drivers/input/mouse.o','ps2mouse','c'),
 ('CONFIG_EVDEV','kernel/drivers/input/evdev.w','build/kernel/drivers/input/evdev.o','evdev','w'),
 ('CONFIG_SOUND','kernel/drivers/sound/sound.c','build/kernel/drivers/sound/sound.o','sound','c'),
 ('CONFIG_USB_XHCI','kernel/drivers/usb/xhci.c','build/kernel/drivers/usb/xhci.o','xhci','c'),
]
ko=[]; wexp=[]; builtin_remove=[]; init_skip=[]
for conf,src,obj,name,kind in mods:
    v=cfg.get(conf,'y')
    if v=='m':
        ko.append(f'modules/{name}.ko')
        builtin_remove.append(obj)
        init_skip.append(conf)
    elif v=='w':
        wexp.append(f'modules/{name}.wexp')
        builtin_remove.append(obj)
        init_skip.append(conf)
# output make fragment
print('MOD_KO = ' + ' '.join(ko))
print('MOD_WEXP = ' + ' '.join(wexp))
print('BUILTIN_REMOVE = ' + ' '.join(builtin_remove))
for conf,src,obj,name,kind in mods:
    v=cfg.get(conf,'y')
    if v=='m':
        print(f'modules/{name}.ko: {obj}')
        print(f'\tmkdir -p modules && cp {obj} modules/{name}.ko')
        print('eoc')
    elif v=='w':
        print(f'modules/{name}.wexp: {src}')
        print(f'\tmkdir -p modules && /usr/bin/wand2c {src} -fw -o modules/{name}.wexp')
        print('eoc')
