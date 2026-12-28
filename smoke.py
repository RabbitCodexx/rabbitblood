from pathlib import Path
import subprocess,sys,os,hashlib,shutil,json,re
lab=Path(__file__).resolve().parent
kit=Path(sys.argv[1]).resolve()
work=lab/sys.argv[2]
env={k:v for k,v in os.environ.items() if k.upper() in ['SYSTEMROOT','WINDIR','TEMP','TMP','SYSTEMDRIVE','COMSPEC','PATHEXT','PROCESSOR_ARCHITECTURE','NUMBER_OF_PROCESSORS']}
env.update(PATH=env['SYSTEMROOT']+'\\System32;'+env['SYSTEMROOT'],LOCALAPPDATA=str(work/'local'),USERPROFILE=str(work/'home'),BLOOD_DB=str(work/'db'),BLOOD_CACHE_DIR=str(work/'cache'),RB_GUI_SMOKE='1',BLOOD_JOBS='4',BLOOD_THREADS='8')
for k in ['LOCALAPPDATA','USERPROFILE','BLOOD_CACHE_DIR']:Path(env[k]).mkdir(exist_ok=True,parents=True)
cc=kit/'bin/rabbitblood.exe'
def call(args,wd,expect=0):
 r=subprocess.run(args,cwd=wd,env=env,capture_output=True,timeout=75)
 print(Path(args[0]).name,*args[1:3],r.returncode,r.stdout[:150],flush=True)
 if r.returncode!=expect: print(r.stderr[-1100:].decode(errors='replace'));sys.exit(1)
 return r
if __name__=='__main__':
 call([cc,'--version'],work)
 topics=json.loads(call([cc,'--json','guide','list'],work).stdout)['topics']
 assert {'ownership','language','traps','errors'} <= {t['id'] for t in topics}
 for topic in topics:
    assert call([cc,'guide',topic['id']],work).stdout.strip()
 rows=(kit/'share/blood/guide/errors.md').read_text(encoding='utf8').splitlines()
 codes=[]
 for row in rows:
    if not row.startswith('| `'):continue
    code,reason,fix=row[3:-2].split(' | ')
    code=code.removesuffix('`')
    assert re.fullmatch('[a-z][a-z0-9_]*',code) and code not in codes
    codes.append(code)
    answer=json.loads(call([cc,'--json','guide',code],work).stdout)
    assert answer['topic']==code and reason in answer['text'] and fix in answer['text']
 assert 'type_mismatch' in codes and 'service_wiring' in codes
 for bad in ('type_mis','../errors','errors.md'):
    call([cc,'guide',bad],work,2)
 print('Offline guide verified',len(topics),'topics and',len(codes),'diagnostics')
 for project in ('hello','gui','widgets'):
    env["BLOOD_DB"]=str(work/("db-"+project))
    wd=work/project
    if not wd.exists():shutil.copytree(kit/'examples'/project,wd)
    (wd/'.git').mkdir(exist_ok=True)
    call([cc,'check'],wd)
    build=call([cc,'build','--release','--opt','3','-o',project+'.exe'],wd)
    assert (b'counter.main' if project=='gui' else (project+'.main').encode()) in build.stdout
    if project=='hello':call([cc,'test','--engine','native'],wd)
    exe=wd/(project+'.exe')
    raw=exe.read_bytes()
    pe=int.from_bytes(raw[60:64],'little')
    subsystem=int.from_bytes(raw[pe+92:pe+94],'little')
    print(project,subsystem,flush=True)
    assert subsystem==(3 if project=='hello' else 2)
    call([exe],wd)
 call([sys.executable,'-B','-S','-c','import rabbitblood as r; assert r.lines(b"a\\n")==1;print(r.lerp(4,8,0.5))'],kit/'python')
