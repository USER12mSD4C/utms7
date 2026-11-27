#!/usr/bin/env python3
import os, subprocess, sys, re
ROOT=os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
umk=os.path.join(ROOT,'UMK')
gen=os.path.join(ROOT,'tools','gen_mods.py')
out=subprocess.check_output([sys.executable,gen], cwd=ROOT).decode()
begin='# BEGIN MODS (generated)\n'
end='# END MODS\n'
s=open(umk).read()
if begin not in s or end not in s:
    print('markers missing', file=sys.stderr); sys.exit(1)
m=re.search(r'^ALL_RAW = (.*)$', s, re.M)
if not m:
    print('ALL_RAW missing', file=sys.stderr); sys.exit(1)
all_raw=m.group(1).split()
remove=set(); guards=[]
for line in out.splitlines():
    if line.startswith('BUILTIN_REMOVE ='):
        remove=set(line.split('=',1)[1].split())
    if line.startswith('INIT_GUARDS ='):
        guards=[x for x in line.split('=',1)[1].split() if x]
vars={}
for vm in re.finditer(r'^([A-Z_]+) = (.*)$', s, re.M):
    vars[vm.group(1)]=vm.group(2).split()
vars['B']=['build']
def expand(tokens):
    r=[]
    for t in tokens:
        t=t.replace('$(B)','build')
        m2=re.match(r'^\$\((.+)\)$',t)
        if m2 and m2.group(1) in vars and m2.group(1)!='B': r.extend(expand(vars[m2.group(1)]))
        else: r.append(t)
    return r
all_f=[x for x in expand(all_raw) if x not in remove]
out2 = out.rstrip() + '\nALL = ' + ' '.join(all_f) + '\n'
pre=s.split(begin)[0]
post=s.split(end)[1]
post=re.sub(r'^ALL = .*\n','', post, count=1, flags=re.M)
open(umk,'w').write(pre+begin+out2+end+post)
# write init guards header
gh=os.path.join(ROOT,'include','config_mods.h')
with open(gh,'w') as f:
    f.write('/* generated from .config by tools/apply_mods.py */\n#pragma once\n')
    for g in guards:
        f.write(f'#define {g} 1\n')
print('ok')
