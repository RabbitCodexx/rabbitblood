"""Package only portable objects shared by two independent runtime probes."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sdk=Path(sys.argv[1]).resolve()
store=sdk/'share/blood/std-store'
dest=store/'objs'
dest.mkdir()
compiler=sdk/'bin/rabbitblood.exe'

def probe(root,name,body,trace):
    job=root/name
    wd=job/'src'
    (wd/'.git').mkdir(parents=True)
    (wd/'package.blood').write_text(f'Package {{ name: "{name}", entry: "{name}.main" }}')
    (wd/'main.blood').write_text(f'namespace {name}\npub fn main() -> u8 {{ {body} }}\n')
    env={k:v for k,v in os.environ.items() if k.upper() in ('SYSTEMROOT','WINDIR','TEMP','TMP','SYSTEMDRIVE','COMSPEC','PATHEXT','PROCESSOR_ARCHITECTURE','NUMBER_OF_PROCESSORS')}
    env.update(PATH=env['SYSTEMROOT']+'\\System32',BLOOD_DB=str(job/'db'),
               BLOOD_CACHE_DIR=str(job/'cache'),LOCALAPPDATA=str(job/'local'),
               USERPROFILE=str(job/'home'),BLOOD_KEEP_STAGE=str(int(trace)),BLOOD_JOBS='4')
    for key in ('BLOOD_CACHE_DIR','LOCALAPPDATA','USERPROFILE'):Path(env[key]).mkdir()
    r=subprocess.run([compiler,'--self-profile','build','--release','--opt','3','-o','probe.exe'],
                     env=env,cwd=wd,capture_output=True,text=True,timeout=120)
    if r.returncode:raise RuntimeError(r.stderr[-1000:])
    subprocess.run([wd/'probe.exe'],env=env,cwd=wd,check=True,timeout=20,stdout=subprocess.PIPE)
    pairs=re.findall(r'^cc-backing (o[0-9a-f]{64}\.o) (b[0-9a-f]{64}\.o)$',r.stderr,re.M)
    hits=re.search(r'objs: compiled=(\d+) local=0 backing=(\d+)',r.stderr)
    if not hits or (trace and not pairs):raise RuntimeError(r.stderr[-1600:])
    print(name,hits[0],flush=True)
    if not trace and int(hits[2])==0:raise RuntimeError('No SDK object reuse')
    return {portable:job/'db/k2-objects'/local for local,portable in pairs}

def worker_probe(root,name,dtype,zero,value):
    # Different scalar types, closures and entry points. Only shared objects
    # with identical code from both cold builds may enter the distribution.
    return probe(root,name,f'''
    provide {{ std.tasks.Tasks = std.tasks.PoolTasks, std.sys.SystemStdio }} {{
        let xs = std.buf.filled<{dtype}>(12345u64, {zero})
        std.tasks.par_for_chunks_mut(mut xs.view_of_mut(), 512, |index: u64, mut block: [{dtype}]| -> () {{
            for i in 0..block.len() {{ block[i] = {value} }}
        }})
        std.sys.Stdio.write_out("ok") ?? return 2
        for i in 0..xs.len() {{ if xs[i] != {value} {{ return 1 }} }}
        0
    }}
    ''',True)

with tempfile.TemporaryDirectory(prefix='rb-std-') as folder:
    root=Path(folder)
    a=probe(root,'minimal','0',True)
    b=probe(root,'console','provide { std.sys.SystemStdio } { std.sys.Stdio.write_out("ok") ?? return 1; 0 }',True)
    c=probe(root,'exitcode','if 4u32 < 6u32 { 0 } else { 2 }',True)
    d=probe(root,'writeout','provide { std.sys.SystemStdio } { std.sys.Stdio.write_out("test") ?? return 3; 0 }',True)
    ints=worker_probe(root,'wordfill','u32','0u32','7u32')
    floats=worker_probe(root,'floatfill','f32','0.0','2.0')
    for first,second in [(a,c),(b,d),(ints,floats)]:
        for key in sorted(first.keys() & second.keys()):
            data=first[key].read_bytes()
            if 0<len(data)<=67108864 and data==second[key].read_bytes():
                path=dest/key
                if path.exists() and path.read_bytes()!=data:
                    raise RuntimeError('Conflicting SDK runtime object')
                path.write_bytes(data)
    print('SDK runtime objects:',len(list(dest.glob('*.o'))),flush=True)
    probe(root,'verifyrt','if 3u32 > 1u32 { 0 } else { 1 }',False)
