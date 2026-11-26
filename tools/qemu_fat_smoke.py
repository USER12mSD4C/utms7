#!/usr/bin/env python3
import os, pty, select, time, subprocess, sys, argparse, tempfile

def run(cmds, timeout=180, iso='utms.iso', img=None, log_path=None, pkill=False):
    cleanup_img = False
    if img is None:
        fd, img = tempfile.mkstemp(prefix='utms-fat-smoke-', suffix='.img')
        os.close(fd)
        cleanup_img = True
    if pkill:
        # Opt-in only: legacy behavior, unsafe in concurrent environments.
        subprocess.run(['pkill','-9','-f', os.path.basename(img)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.5)
    subprocess.check_call(['dd','if=/dev/zero','of='+img,'bs=1M','count=64'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    qemu = ['qemu-system-x86_64','-cdrom',iso,'-m','1024M','-serial','stdio','-display','none',
            '-no-reboot','-no-shutdown','-drive','id=disk1,file='+img+',format=raw,if=none',
            '-device','ahci,id=ahci','-device','ide-hd,drive=disk1,bus=ahci.0','-boot','d']
    m,s = pty.openpty()
    p = subprocess.Popen(qemu, stdin=s, stdout=s, stderr=s, close_fds=True)
    os.close(s)
    out = bytearray()
    scan = 0

    def read_until(pred, tmo=30):
        nonlocal scan
        end = time.time() + tmo
        while time.time() < end:
            r,_,_ = select.select([m], [], [], 0.1)
            if r:
                try:
                    d = os.read(m, 4096)
                except OSError:
                    break
                if not d:
                    break
                out.extend(d)
            chunk = bytes(out[scan:])
            if pred(chunk):
                # advance past current end; callers that need same-chunk matching should scan manually
                scan = len(out)
                return True
        scan = len(out)
        return False

    def send(line):
        os.write(m, (line + '\n').encode())

    def wait_prompt(tmo=45):
        # Prompt can be "user@utms" or "$ " depending on shell formatting/serial interleaving.
        return read_until(lambda b: b'user@utms' in b or b'$ ' in b, tmo)

    try:
        if not read_until(lambda b: b'UTMS7 shell ready' in b, 120):
            return 1, bytes(out), 'no shell ready', img
        if not wait_prompt(60):
            return 1, bytes(out), 'no prompt', img
        # let netd settle; drain some noise and resync to a prompt
        read_until(lambda b: b'DHCP failed' in b or b'DHCP IP' in b, 15)
        time.sleep(1)
        send('')
        wait_prompt(20)
        for c in cmds:
            send(c)
            if not wait_prompt(60):
                return 1, bytes(out), f'timeout after {c}', img
            time.sleep(0.2)
        send('echo __SMOKE_DONE__')
        read_until(lambda b: b'__SMOKE_DONE__' in b, 30)
        return 0, bytes(out), 'ok', img
    finally:
        p.terminate()
        try: p.wait(timeout=3)
        except Exception: p.kill()
        try: os.close(m)
        except Exception: pass
        if log_path:
            try:
                with open(log_path, 'wb') as f:
                    f.write(out)
            except Exception:
                pass
        if cleanup_img and not log_path:
            # keep temp img for debugging when no explicit log requested? remove to avoid clutter
            try: os.remove(img)
            except Exception: pass

if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', default='utms.iso')
    ap.add_argument('--img', default=None, help='Use explicit disk image path (not deleted)')
    ap.add_argument('--log', default=None, help='Write serial log to this path')
    ap.add_argument('--timeout', type=int, default=180)
    ap.add_argument('--pkill', action='store_true', help='UNSAFE: pkill matching qemu processes; off by default')
    args = ap.parse_args()
    cmds = [
        'udisk gpt /dev/sda',
        'udisk create /dev/sda 32 fat32',
        'udisk mkfs fat32 /dev/sda1',
        'mkdir /boot',
        'udisk mount /dev/sda1 /boot',
        'mkdir /boot/EFI',
        'echo hello > /boot/HELLO.TXT',
        'cat /boot/HELLO.TXT',
        'ls /boot',
    ]
    rc, out, msg, img = run(cmds, timeout=args.timeout, iso=args.iso, img=args.img, log_path=args.log, pkill=args.pkill)
    text = out.decode('latin1', 'ignore')
    sys.stdout.write(text)
    print('\n---RESULT---')
    print(msg)
    print('img=' + img)
    if args.log:
        print('log=' + args.log)
    ok = ('hello' in text and 'HELLO' in text.upper() and '__SMOKE_DONE__' in text and 'FAILED' not in text)
    print('SMOKE=' + ('PASS' if ok else 'FAIL'))
    sys.exit(0 if ok else 1)
