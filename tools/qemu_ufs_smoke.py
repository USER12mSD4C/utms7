#!/usr/bin/env python3
import os, pty, select, subprocess, sys, tempfile, time, argparse


def build_temp_iso(iso_out):
    """Build a minimal UFS smoke ISO from already-built artifacts."""
    work = tempfile.mkdtemp(prefix='ufsiso-')
    iso_dir = os.path.join(work, 'iso')
    os.makedirs(os.path.join(iso_dir, 'boot', 'grub'), exist_ok=True)
    os.makedirs(os.path.join(iso_dir, 'modules'), exist_ok=True)
    subprocess.check_call(['cp', 'build/kernel.bin', os.path.join(iso_dir, 'boot', 'kernel.bin')])
    subprocess.check_call(['cp', 'build/bin/ufssmoke.bin', os.path.join(iso_dir, 'modules', 'ufssmoke.bin')])
    cfg = '''set timeout=0
set default=0
menuentry "UFS Smoke" {
    multiboot2 /boot/kernel.bin
    module2 /modules/ufssmoke.bin init
    boot
}
'''
    with open(os.path.join(iso_dir, 'boot', 'grub', 'grub.cfg'), 'w') as f:
        f.write(cfg)
    subprocess.check_call(['grub-mkrescue', '-o', iso_out, iso_dir], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return work


def run(iso, img, timeout=180, log_path=None):
    qemu = ['qemu-system-x86_64', '-cdrom', iso, '-m', '1024M', '-serial', 'stdio', '-display', 'none',
            '-no-reboot', '-no-shutdown',
            '-drive', f'id=disk1,file={img},format=raw,if=none',
            '-device', 'ahci,id=ahci', '-device', 'ide-hd,drive=disk1,bus=ahci.0',
            '-boot', 'd']
    m, s = pty.openpty()
    p = subprocess.Popen(qemu, stdin=s, stdout=s, stderr=s, close_fds=True)
    os.close(s)
    out = bytearray()
    end = time.time() + timeout
    status = 'timeout'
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
                if b'UFSSMOKE PASS' in out:
                    status = 'pass-marker'
                    time.sleep(0.5)
                    for _ in range(30):
                        r, _, _ = select.select([m], [], [], 0.05)
                        if not r:
                            break
                        try:
                            out.extend(os.read(m, 4096))
                        except OSError:
                            break
                    break
                if b'UFSSMOKE FAIL' in out or b'[BAD]' in out:
                    status = 'fail-marker'
                    time.sleep(0.5)
                    for _ in range(30):
                        r, _, _ = select.select([m], [], [], 0.05)
                        if not r:
                            break
                        try:
                            out.extend(os.read(m, 4096))
                        except OSError:
                            break
                    break
            if p.poll() is not None:
                for _ in range(50):
                    r, _, _ = select.select([m], [], [], 0.02)
                    if not r:
                        break
                    try:
                        out.extend(os.read(m, 4096))
                    except OSError:
                        break
                status = status if status != 'timeout' else 'qemu-exit'
                break
    finally:
        p.terminate()
        try:
            p.wait(timeout=3)
        except Exception:
            p.kill()
        try:
            os.close(m)
        except Exception:
            pass
    if log_path:
        with open(log_path, 'wb') as f:
            f.write(out)
    return status, bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', default=None, help='Use existing ISO; default builds temp smoke ISO from build artifacts')
    ap.add_argument('--timeout', type=int, default=180)
    ap.add_argument('--log', default=None)
    ap.add_argument('--img', default=None)
    args = ap.parse_args()

    tmp = None
    iso = args.iso
    if iso is None:
        iso = os.path.join(tempfile.gettempdir(), f'utms_ufs_smoke_{os.getpid()}.iso')
        tmp = build_temp_iso(iso)
    img = args.img or os.path.join(tempfile.gettempdir(), f'diskufs_{os.getpid()}.img')
    subprocess.check_call(['dd', 'if=/dev/zero', f'of={img}', 'bs=1M', 'count=64'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    log_path = args.log or os.path.join(tempfile.gettempdir(), f'ufs_smoke_{os.getpid()}.log')
    status, out = run(iso, img, timeout=args.timeout, log_path=log_path)
    text = out.decode('latin1', 'ignore')
    sys.stdout.write(text)
    print('\n---RESULT---')
    print('status=' + status)
    print('log=' + log_path)
    ok = 'UFSSMOKE PASS' in text and 'UFSSMOKE FAIL' not in text and '[BAD]' not in text
    print('SMOKE=' + ('PASS' if ok else 'FAIL'))
    if tmp:
        pass
    return 0 if ok else 1


if __name__ == '__main__':
    raise SystemExit(main())
