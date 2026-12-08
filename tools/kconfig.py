#!/usr/bin/env python3
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONFIG = os.path.join(ROOT, '.config')
CONFIG_H = os.path.join(ROOT, 'include', 'config.h')

# name, prompt, kind(y/n/m), default, deps, section
OPTS = [
    ('Kernel features', None, None, None, None),
    ('CONFIG_AI_SYSCALLS','AI/math fast-path syscalls','bool','y',[]),
    ('CONFIG_PROCFS','procfs (/proc)','tristate','y',[]),
    ('CONFIG_DEVFS','devfs (/dev)','tristate','y',[]),
    ('Drivers - Graphics', None, None, None, None),
    ('CONFIG_DRM','DRM/KMS core','tristate','y',[]),
    ('CONFIG_I915','Intel i915','tristate','y',['CONFIG_DRM']),
    ('CONFIG_AMDGPU','AMD GPU','tristate','y',['CONFIG_DRM']),
    ('CONFIG_NOUVEAU','Nouveau/NVIDIA','tristate','n',['CONFIG_DRM']),
    ('Drivers - Input', None, None, None, None),
    ('CONFIG_PS2_KEYBOARD','PS/2 keyboard','tristate','y',[]),
    ('CONFIG_PS2_MOUSE','PS/2 mouse','tristate','y',[]),
    ('CONFIG_EVDEV','evdev','tristate','y',[]),
    ('Drivers - Storage', None, None, None, None),
    ('CONFIG_AHCI','AHCI/SATA','tristate','y',[]),
    ('CONFIG_UDISK','UDISK','tristate','y',[]),
    ('Drivers - USB', None, None, None, None),
    ('CONFIG_USB','USB core','tristate','y',[]),
    ('CONFIG_USB_XHCI','xHCI','tristate','y',['CONFIG_USB']),
    ('CONFIG_USB_HID','USB HID','tristate','y',['CONFIG_USB']),
    ('CONFIG_USB_STORAGE','USB storage','tristate','y',['CONFIG_USB']),
    ('Drivers - Sound', None, None, None, None),
    ('CONFIG_SOUND','Sound core','tristate','y',[]),
    ('Drivers - Net', None, None, None, None),
    ('CONFIG_NET','Network stack','tristate','y',[]),
    ('CONFIG_E1000','Intel e1000','tristate','y',['CONFIG_NET']),
    ('CONFIG_RTL8139','Realtek RTL8139','tristate','y',['CONFIG_NET']),
    ('Filesystems', None, None, None, None),
    ('CONFIG_UFS','UFS','tristate','y',[]),
    ('CONFIG_FAT','FAT','tristate','y',[]),
    ('CONFIG_EXT4','ext4 (read)','tristate','y',[]),
    ('Debug/Diag', None, None, None, None),
    ('CONFIG_I915_DIAG','i915 diag','bool','y',[]),
    ('CONFIG_SERIAL_LOG','Serial logging','bool','y',[]),
    ('Hardware bringup', None, None, None, None),
    ('CONFIG_I915_MMIO_READONLY','i915 MMIO read-only snapshot','bool','y',[]),
    ('CONFIG_I915_HW_BRINGUP','i915 hardware bringup','bool','n',[]),
    ('CONFIG_AMDGPU_HW_BRINGUP','amdgpu hardware bringup','bool','n',[]),
    ('CONFIG_AMDGPU_PROBE','amdgpu probe (read-only identity snapshot)','bool','n',[]),
]

def defaults():
    v={}
    for o in OPTS:
        if o[1] is None: continue
        v[o[0]]=o[3]
    return v

def load():
    v=defaults()
    if os.path.exists(CONFIG):
        for line in open(CONFIG):
            line=line.strip()
            if not line or line.startswith('#'): continue
            if '=' in line:
                k,val=line.split('=',1)
                k=k.strip(); val=val.strip()
                if k in v:
                    if val in ('y','m','n'): v[k]=val
                    elif val in ('1','true','True'): v[k]='y'
                    elif val in ('0','false','False'): v[k]='n'
    return v

def save(v):
    with open(CONFIG,'w') as f:
        f.write('# UTMS7 kernel configuration\n# y=builtin, m=module, n=disabled\n')
        for o in OPTS:
            if o[1] is None:
                f.write(f'\n# {o[0]}\n')
                continue
            name=o[0]; val=v.get(name,o[3])
            f.write(f'{name}={val}\n')
    os.makedirs(os.path.dirname(CONFIG_H), exist_ok=True)
    with open(CONFIG_H,'w') as f:
        f.write('/* Generated from .config - do not edit manually */\n')
        f.write('#ifndef UTMS_CONFIG_H\n#define UTMS_CONFIG_H\n\n')
        for o in OPTS:
            if o[1] is None:
                f.write(f'\n/* {o[0]} */\n')
                continue
            name=o[0]; val=v.get(name,o[3])
            if val=='y':
                f.write(f'#define {name} 1\n')
                f.write(f'#define {name}_MODULE 0\n')
            elif val=='m':
                f.write(f'/* #undef {name} */\n')
                f.write(f'#define {name}_MODULE 1\n')
            else:
                f.write(f'/* #undef {name} */\n')
                f.write(f'#define {name}_MODULE 0\n')
        f.write('\n#endif\n')

if __name__=='__main__':
    cmd=sys.argv[1] if len(sys.argv)>1 else 'gen'
    v=load()
    if cmd=='gen' or cmd=='defconfig':
        save(v); print('ok')
    elif cmd=='get':
        print(v.get(sys.argv[2],'n'))
    elif cmd=='set':
        v[sys.argv[2]]=sys.argv[3]; save(v)
    elif cmd=='list':
        for o in OPTS:
            if o[1] is None: continue
            print(o[0], v.get(o[0],o[3]))
    else:
        save(v); print('ok')
