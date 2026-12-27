"""Check native generation with just the bundled link libraries and CPython."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sdk=Path(sys.argv[1]).resolve()
sys.path.insert(0,str(sdk/'tools'))
import rbpython

for declaration in ('extern int32_t read_it(char *data);','extern void bad(void);',
                    'extern int32_t broken(void); forbidden();','extern double __bad(void);'):
    try:
        rbpython.render(declaration+'\n/* Embedding runtime:', 'demo')
    except ValueError:
        pass
    else:
        raise AssertionError(declaration)

with tempfile.TemporaryDirectory(prefix='rb-module-') as folder:
    temp=Path(folder)
    wd=temp/'Test package'
    (wd/'.git').mkdir(parents=True)
    (wd/'package.blood').write_text('Package { name: "mathdemo", ffi: Ffi { symbols: ["demo_*"] } }')
    (wd/'main.blood').write_text('''namespace mathdemo
@export("demo_lerp")
pub fn lerp(x: f64, y: f64, t: f64) -> f64 { x + (y - x) * t }
@export("demo_i32")
pub fn signed(x: i32) -> i32 { x }
@export("demo_u64")
pub fn unsigned(x: u64) -> u64 { x }
@export("demo_count")
pub fn count(data: [u8]) -> u64 { data.len() }
@export("demo_total")
pub fn total(x: [u8], y: [u8], n: u8) -> u64 { x.len() + y.len() + n.to_u64() }
@export("demo_float")
pub fn single(x: f32) -> f32 { x * 0.5 }
@export("demo_empty")
pub fn empty() -> i64 { 73i64 }
''')
    out=temp/'Built modules'
    env={k:v for k,v in os.environ.items() if k.upper() in ('SYSTEMROOT','WINDIR','TEMP','TMP','SYSTEMDRIVE','COMSPEC','PATHEXT','PROCESSOR_ARCHITECTURE','NUMBER_OF_PROCESSORS')}
    env.update(PATH=env['SYSTEMROOT']+'\\System32', LIB=str(sdk/'bin/rabbit-toolchain/lib'),
               BLOOD_DB=str(temp/'db'),BLOOD_CACHE_DIR=str(temp/'cache'),LOCALAPPDATA=str(temp/'local'),
               USERPROFILE=str(temp/'home'),BLOOD_JOBS='4')
    for k in ['BLOOD_CACHE_DIR','LOCALAPPDATA','USERPROFILE']:Path(env[k]).mkdir()
    cmd=[sys.executable,'-B','-S',sdk/'tools/rbpython.py',wd,'mathdemo','--name','generated_demo','--out',out]
    subprocess.run(cmd,env=env,check=True)
    stub=(out/'generated_demo.pyi').read_text()
    compile(stub,'generated_demo.pyi','exec')
    assert 'def demo_count(arg0: bytes | bytearray | memoryview, /) -> int:' in stub
    assert 'def demo_empty() -> int:' in stub
    assert subprocess.run(cmd,env=env,capture_output=True).returncode!=0
    subprocess.run([sys.executable,'-B','-S','-c','''
import generated_demo as d
assert d.__file__.endswith('.pyd')
assert d.demo_lerp(4,8,0.5)==6.0
assert d.demo_i32(-(2**31))==-(2**31)
assert d.demo_i32(2**31-1)==2**31-1
assert d.demo_u64(2**64-1)==2**64-1
assert d.demo_total(b'a',b'bc',255)==258
assert d.demo_float(3.5)==1.75
assert d.demo_empty()==73
from array import array
data=bytearray(b'abcd')
assert d.demo_total(data,memoryview(data)[1:],1)==8
data.extend(b'!')
assert d.demo_count(array('B',[1,2]))==2
for a,b in [(memoryview(b'abcd')[::2],1),(b'abc',-1),('invalid',1),
            (array('H',[1,2]),1),(memoryview(b'1234').cast('B',(2,2)),1)]:
    try:d.demo_total(data,a,b)
    except (BufferError,TypeError,OverflowError):pass
    else:raise AssertionError(a)
    data.extend(b'!')
try:d.demo_total(b'a',b'bc',256)
except OverflowError:pass
else:raise AssertionError('u8 overflow')
for n in (0,1,15,16,17,10001):
    assert d.demo_count(b'\\x00\\xff'*n)==2*n
for f,a,e in ((d.demo_i32,2**31,OverflowError),(d.demo_i32,-2**31-1,OverflowError),
              (d.demo_u64,-1,OverflowError),(d.demo_u64,2**64,OverflowError),
              (d.demo_count,'a',TypeError),(d.demo_count,None,TypeError),
              (d.demo_lerp,2,TypeError)):
    try:f(a)
    except e:pass
    else:raise AssertionError(a)
print("Generated native CPython module passed")
'''],env=env,cwd=out,check=True)
