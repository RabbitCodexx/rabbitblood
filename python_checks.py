from concurrent.futures import ThreadPoolExecutor
import math,random,sys
from pathlib import Path
sys.path.insert(0,str(Path(sys.argv[1]).resolve()/'python'))
import rabbitblood as rb
assert rb.__file__.endswith('rabbitblood.pyd')
def batch(seed):
 r=random.Random(seed)
 for size in (0,1,7,15,16,17,31,32,33,63,64,65,4095,4096,4097,65537):
    data=r.randbytes(size)+b'\x00\n\xff\xfe\n'
    assert rb.lines(data)==data.count(b'\n')
 for n in range(500):
    x,y,t=r.uniform(-1e5,1e5),r.uniform(-1e5,1e5),r.random()
    assert math.isclose(rb.lerp(x,y,t),x+(y-x)*t,rel_tol=1e-12,abs_tol=1e-10)
with ThreadPoolExecutor(max_workers=4) as pool:list(pool.map(batch,range(8)))
assert rb.lines(b'')==0 and rb.lines(b'\n')==1 and rb.lines('東京\n'.encode())==1
for fn,a in [(rb.lines,('text',)),(rb.lines,(None,)),(rb.lerp,(0,1)),(rb.lerp,(None,1,2)),(rb.lines,(bytearray(b'abc'),))]:
 try:fn(*a)
 except TypeError:pass
 else:raise AssertionError(a)
print(sys.version.split()[0],'4000 lerps, 131 byte buffers and 5 argument errors passed')
