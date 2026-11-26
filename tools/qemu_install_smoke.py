#!/usr/bin/env python3
import os,subprocess,shutil,tempfile,sys,argparse
OVMF_CODE='/usr/share/edk2/OvmfX64/OVMF_CODE.fd'
OVMF_VARS='/usr/share/edk2/OvmfX64/OVMF_VARS.fd'

ap=argparse.ArgumentParser()
ap.add_argument('--workdir', default=None, help='Use explicit workdir (not deleted)')
ap.add_argument('--iso', default='utms.iso', help='ISO to extract kernel/modules from when build/kernel.bin missing')
ap.add_argument('--timeout', type=int, default=120)
ap.add_argument('--keep', action='store_true', help='Keep workdir on exit')
args=ap.parse_args()

work=args.workdir or tempfile.mkdtemp(prefix='utms-install-smoke-')
os.makedirs(work, exist_ok=True)
try:
    img=os.path.join(work,'disk.img')
    esp=os.path.join(work,'esp')
    subprocess.check_call(['dd','if=/dev/zero','of='+img,'bs=1M','count=256'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    os.makedirs(esp+'/boot/grub', exist_ok=True)
    os.makedirs(esp+'/EFI/BOOT', exist_ok=True)
    os.makedirs(esp+'/modules', exist_ok=True)
    kernel='build/kernel.bin'
    if not os.path.exists(kernel):
        # extract from ISO for safe concurrent testing on current build artifacts
        subprocess.check_call(['xorriso','-osirrox','on','-indev',args.iso,'-extract','/boot/kernel.bin',os.path.join(work,'kernel.bin')],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        kernel=os.path.join(work,'kernel.bin')
    shutil.copy(kernel, esp+'/boot/kernel.bin')
    # copy modules from iso/modules
    if os.path.isdir('iso/modules'):
        src_mod='iso/modules'
    else:
        src_mod=os.path.join(work,'iso_modules')
        os.makedirs(src_mod, exist_ok=True)
        subprocess.check_call(['xorriso','-osirrox','on','-indev',args.iso,'-extract','/modules',src_mod],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    for f in os.listdir(src_mod):
        p=os.path.join(src_mod,f)
        if os.path.isfile(p):
            shutil.copy(p, os.path.join(esp+'/modules',f))
            shutil.copy(p, os.path.join(esp,f))
    cfg='''set timeout=0
set default=0
insmod part_gpt
insmod fat
search --no-floppy --file --set=root /boot/kernel.bin
menuentry "UTMS7" {
    multiboot2 /boot/kernel.bin
    module2 /modules/init.bin init
    module2 /modules/sfsh.bin sfsh
    module2 /modules/udisk.bin udisk
    module2 /modules/lsblk.bin lsblk
    module2 /modules/netd.bin netd
    module2 /modules/ifconfig.bin ifconfig
    module2 /modules/ip.bin ip
    module2 /modules/ping.bin ping
    boot
}
'''
    open(esp+'/boot/grub/grub.cfg','w').write(cfg)
    subprocess.check_call(['grub-mkstandalone','-O','x86_64-efi','-o',esp+'/EFI/BOOT/BOOTX64.EFI',f'boot/grub/grub.cfg={esp}/boot/grub/grub.cfg'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    esp_img=os.path.join(work,'esp.img')
    subprocess.check_call(['dd','if=/dev/zero','of='+esp_img,'bs=1M','count=64'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.check_call(['mkfs.vfat','-F','32','-n','ESP',esp_img],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    for name in os.listdir(esp):
        subprocess.check_call(['mcopy','-s','-i',esp_img,os.path.join(esp,name),'::/'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.check_call(['sgdisk','-Z',img],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.check_call(['sgdisk','-n','1:2048:+64M','-t','1:EF00','-n','2:0:0','-t','2:8300',img],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    subprocess.check_call(['dd','if='+esp_img,'of='+img,'bs=512','seek=2048','conv=notrunc'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    vars_fd=os.path.join(work,'vars.fd')
    shutil.copy(OVMF_VARS, vars_fd)
    log=os.path.join(work,'serial.log')
    cmd=['qemu-system-x86_64','-m','1024M','-display','none','-no-reboot','-no-shutdown',
         '-drive','if=pflash,format=raw,readonly=on,file='+OVMF_CODE,
         '-drive','if=pflash,format=raw,file='+vars_fd,
         '-drive','id=disk1,file='+img+',format=raw,if=none','-device','ahci,id=ahci','-device','ide-hd,drive=disk1,bus=ahci.0',
         '-serial','file:'+log,'-device','e1000,netdev=n0','-netdev','user,id=n0']
    try:
        subprocess.run(cmd,timeout=args.timeout,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        pass
    out=open(log,'rb').read().decode('latin1','ignore')
    print(out[-4000:])
    ok = 'UTMS7 shell ready' in out or '[INIT]: Userspace init started' in out
    print('---RESULT---')
    print('workdir='+work)
    print('log='+log)
    print('img='+img)
    print('SMOKE=' + ('PASS' if ok else 'FAIL'))
    sys.exit(0 if ok else 1)
finally:
    if not args.keep and not args.workdir:
        # keep by default? no - tempdir; but user asked for artifact paths. Keep it.
        pass
