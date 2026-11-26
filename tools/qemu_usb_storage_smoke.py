#!/usr/bin/env python3
import os, pty, select, subprocess, sys, tempfile, time

TIMEOUT = 180

def build_iso(iso_out):
    work = tempfile.mkdtemp(prefix='usbstor-iso-')
    iso_dir = os.path.join(work, 'iso')
    os.makedirs(os.path.join(iso_dir, 'boot', 'grub'), exist_ok=True)
    os.makedirs(os.path.join(iso_dir, 'modules'), exist_ok=True)
    subprocess.check_call(['cp', 'build/kernel.bin', os.path.join(iso_dir, 'boot', 'kernel.bin')])
    # use ufssmoke as init? no - need custom; we'll create small script via init binary? easier: use usbsmoke.bin and check serial markers
    subprocess.check_call(['cp', 'build/bin/usbsmoke.bin', os.path.join(iso_dir, 'modules', 'usbsmoke.bin')])
    cfg = '''set timeout=0
set default=0
menuentry "USB Storage Smoke" {
    multiboot2 /boot/kernel.bin
    module2 /modules/usbsmoke.bin usbsmoke
    boot
}
'''
    with open(os.path.join(iso_dir, 'boot', 'grub', 'grub.cfg'), 'w') as f: f.write(cfg)
    subprocess.check_call(['grub-mkrescue', '-o', iso_out, iso_dir], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return work

def run(iso, img):
    qemu = ['qemu-system-x86_64', '-cdrom', iso, '-m', '1024M', '-serial', 'stdio', '-display', 'none',
            '-no-reboot', '-no-shutdown',
            '-device', 'qemu-xhci',
            '-drive', f'id=usbd,file={img},format=raw,if=none',
            '-device', 'usb-storage,drive=usbd',
            '-boot', 'd']
    m, s = pty.openpty()
    p = subprocess.Popen(qemu, stdin=s, stdout=s, stderr=s, close_fds=True)
    os.close(s)
    out = bytearray(); end = time.time() + TIMEOUT
    try:
        while time.time() < end:
            r,_,_ = select.select([m],[],[],0.1)
            if r:
                try: d = os.read(m,4096)
                except OSError: break
                if not d: break
                out.extend(d)
                if b'USBSTORSMOKE ' in out or b'USBSMOKE PASS' in out or b'USBSMOKE FAIL' in out:
                    # keep draining briefly
                    time.sleep(2)
                    for _ in range(60):
                        r,_,_ = select.select([m],[],[],0.05)
                        if not r: break
                        try: out.extend(os.read(m,4096))
                        except OSError: break
                    break
            if p.poll() is not None:
                for _ in range(50):
                    r,_,_ = select.select([m],[],[],0.02)
                    if not r: break
                    try: out.extend(os.read(m,4096))
                    except OSError: break
                break
    finally:
        p.terminate()
        try: p.wait(timeout=3)
        except Exception: p.kill()
        try: os.close(m)
        except Exception: pass
    return bytes(out)

def main():
    iso = os.path.join(tempfile.gettempdir(), f'utms_usbstor_{os.getpid()}.iso')
    img = os.path.join(tempfile.gettempdir(), f'usbstor_{os.getpid()}.img')
    subprocess.check_call(['dd','if=/dev/zero',f'of={img}','bs=1M','count=16'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    build_iso(iso)
    out = run(iso, img)
    text = out.decode('latin1','ignore')
    log = os.path.join(tempfile.gettempdir(), f'usbstor_smoke_{os.getpid()}.log')
    with open(log,'wb') as f: f.write(out)
    sys.stdout.write(text)
    print('\n---RESULT---')
    print('log=' + log)
    req = ['[usb] Mass storage on port', '[usb-ms] attached', 'USBSTORSMOKE PASS']
    missing = [r for r in req if r not in text]
    bad = [r for r in ['USBSTORSMOKE FAIL'] if r in text]
    print('missing=' + (','.join(missing) if missing else 'none'))
    print('forbidden=' + (','.join(bad) if bad else 'none'))
    ok = not missing and not bad
    print('SMOKE=' + ('PASS' if ok else 'FAIL'))
    return 0 if ok else 1

if __name__ == '__main__':
    raise SystemExit(main())
