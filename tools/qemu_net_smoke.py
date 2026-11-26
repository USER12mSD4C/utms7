#!/usr/bin/env python3
import os,subprocess,tempfile,shutil,sys,time
work=tempfile.mkdtemp(prefix='utms-netsmoke-')
iso='/tmp/utms-netsmoke.iso'
log=os.path.join(work,'serial.log')
try:
    subprocess.check_call(['cp','-a','iso/.',work+'/iso/'])
    cfg=open(work+'/iso/boot/grub/grub.cfg').read()
    # boot to shell, netd will run via init; we'll inject commands via monitor? simpler: create init module replacement? No, easier: use expect via pty not here.
    # Instead, build a small net smoke bin as init module.
    subprocess.check_call(['grub-mkrescue','-o',iso,work+'/iso'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    print('ISO ready; manual net smoke requires interactive shell or dedicated init module')
finally:
    pass
