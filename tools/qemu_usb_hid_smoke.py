#!/usr/bin/env python3
import os, pty, select, subprocess, sys, time

ISO = 'utms.iso'
TIMEOUT = 150

def run(extra_dev):
    qemu = [
        'qemu-system-x86_64',
        '-cdrom', ISO,
        '-m', '1024M',
        '-serial', 'stdio',
        '-display', 'none',
        '-no-reboot', '-no-shutdown',
        '-device', 'qemu-xhci',
    ] + extra_dev + ['-boot', 'd']
    m, s = pty.openpty()
    p = subprocess.Popen(qemu, stdin=s, stdout=s, stderr=s, close_fds=True)
    os.close(s)
    out = bytearray()
    end = time.time() + TIMEOUT
    try:
        while time.time() < end:
            r, _, _ = select.select([m], [], [], 0.1)
            if r:
                try:
                    d = os.read(m, 4096)
                except OSError:
                    break
                if not d:
                    break
                out.extend(d)
                if b'USBSMOKE PASS' in out or b'USBSMOKE FAIL' in out:
                    time.sleep(1)
                    for _ in range(30):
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

def check(text, required, forbidden=None):
    forbidden = forbidden or []
    missing = [m for m in required if m not in text]
    bad = [m for m in forbidden if m in text]
    return missing, bad

def main():
    if not os.path.exists(ISO):
        print('SMOKE=FAIL reason=missing_iso')
        return 2
    cases = [
        ('kbd', ['-device','usb-kbd'], ['[usb] HID boot keyboard', 'USBSMOKE PASS'], ['USBSMOKE FAIL']),
        ('mouse', ['-device','usb-mouse'], ['[usb] HID boot mouse', 'USBSMOKE PASS'], ['USBSMOKE FAIL']),
        ('kbd+mouse', ['-device','usb-kbd','-device','usb-mouse'], ['[usb] HID boot keyboard', '[usb] HID boot mouse', 'USBSMOKE PASS'], ['USBSMOKE FAIL']),
    ]
    overall = True
    for name, devs, req, forb in cases:
        out = run(devs)
        text = out.decode('latin1','ignore')
        log = f'/tmp/usb_hid_{name}.log'
        with open(log, 'wb') as f: f.write(out)
        missing, bad = check(text, req, forb)
        ok = not missing and not bad
        overall &= ok
        print(f'---CASE {name}---')
        print('log=' + log)
        print('missing=' + (','.join(missing) if missing else 'none'))
        print('forbidden=' + (','.join(bad) if bad else 'none'))
        # show key lines
        for line in text.splitlines():
            if '[usb]' in line or 'xhci' in line.lower() or 'USBSMOKE' in line:
                print(line)
        print('CASE=' + ('PASS' if ok else 'FAIL'))
    print('SMOKE=' + ('PASS' if overall else 'FAIL'))
    return 0 if overall else 1

if __name__ == '__main__':
    raise SystemExit(main())
