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
# get ALL_RAW items from UMK
m=re.search(r'^ALL_RAW = (.*)$', s, re.M)
if not m:
    print('ALL_RAW missing', file=sys.stderr); sys.exit(1)
all_raw=m.group(1).split()
remove=set()
for line in out.splitlines():
    if line.startswith('BUILTIN_REMOVE ='):
        remove=set(line.split('=',1)[1].split())
all_f=[x for x in all_raw if x not in remove]
# expand known groups? ALL_RAW uses vars; easier to just set BUILTIN_REMOVE and rely on filter-out in UMK? But umk filter-out failed earlier.
# expand by reading var defs
vars={}
for vm in re.finditer(r'^([A-Z_]+) = (.*)$', open(umk).read(), re.M):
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
all_exp=expand(all_raw)
all_f=[x for x in all_exp if x not in remove]
# write ALL with $(B) back for readability? not necessary
out2 = out.rstrip() + '\nALL = ' + ' '.join(all_f) + '\n'
pre=s.split(begin)[0]
post=s.split(end)[1]
# remove old ALL = line in post
post=re.sub(r'^ALL = .*\n','', post, count=1, flags=re.M)
open(umk,'w').write(pre+begin+out2+end+post)
print('ok')
