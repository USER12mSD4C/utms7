#!/usr/bin/env python3
import os, pty, select, subprocess, sys, time

ISO = 'utms.iso'
TIMEOUT = 120

def run():
    qemu = [
        'qemu-system-x86_64',
        '-cdrom', ISO,
        '-m', '1024M',
        '-serial', 'stdio',
        '-display', 'none',
        '-no-reboot', '-no-shutdown',
        '-device', 'qemu-xhci',
        '-device', 'usb-kbd',
        '-boot', 'd',
    ]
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
                # early exit on definitive markers
                if b'USBSMOKE PASS' in out or b'USBSMOKE FAIL' in out:
                    time.sleep(1)
                    # drain
                    for _ in range(20):
                        r,_,_ = select.select([m],[],[],0.05)
                        if not r: break
                        try: out.extend(os.read(m,4096))
                        except OSError: break
                    break
            if p.poll() is not None:
                # drain remaining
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
    if not os.path.exists(ISO):
        print('SMOKE=FAIL reason=missing_iso')
        return 2
    out = run()
    text = out.decode('latin1', 'ignore')
    sys.stdout.write(text)
    print('\n---RESULT---')
    markers = [
        '[usb] probe: scanning PCI class 0x0C03',
        'xHCI',
        '[xhci] port',
        'HID boot keyboard',
        '[xhci] USB keyboard ready',
    ]
    missing = [m for m in markers if m not in text]
    ok = not missing and 'USBSMOKE FAIL' not in text
    print('markers_missing=' + (','.join(missing) if missing else 'none'))
    print('SMOKE=' + ('PASS' if ok else 'FAIL'))
    return 0 if ok else 1

if __name__ == '__main__':
    raise SystemExit(main())
