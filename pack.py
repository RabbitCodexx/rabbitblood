import ctypes as c,struct,hashlib,sys,shutil,subprocess,os
from pathlib import Path
base=Path(__file__).resolve().parent
os.chdir(base)
root=Path('\\\\?\\'+str(Path(sys.argv[1]).resolve()))
dest=Path(sys.argv[2]).resolve()
codec=c.WinDLL('cabinet.dll',use_last_error=True)
h=c.c_void_p()
assert codec.CreateCompressor(4,None,c.byref(h))
block=4*1024*1024
buf=c.create_string_buffer(2*block)
n=c.c_size_t()
items=[]
def paths():return sorted(f for f in root.rglob('*') if f.is_file() and f.name!='SHA256SUMS.txt')
def sha(f):
 with f.open('rb') as src:return hashlib.file_digest(src,'sha256').hexdigest()
manifest=root/'SHA256SUMS.txt'
manifest.write_text(''.join(f'{sha(f)}  {f.relative_to(root)}\n' for f in paths()))
with open('payload.bin','wb') as out:
 for f in sorted([*paths(),manifest]):
    rel=str(f.relative_to(root))
    assert not f.is_symlink() and all(ch.isalnum() or ch in '._- \\' for ch in rel)
    items.append('{L"'+rel.replace('\\','\\\\')+'",'+str(f.stat().st_size)+'ULL},')
    with f.open('rb') as source:
        while data:=source.read(block):
            assert codec.Compress(h,data,c.c_size_t(len(data)),buf,c.c_size_t(len(buf)),c.byref(n)),c.get_last_error()
            out.write(struct.pack('<I',n.value));out.write(buf[:n.value])
codec.CloseCompressor(h)
p=Path('payload.bin')
Path('payload.h').write_text(f'const long long archive_size={p.stat().st_size};\nconst unsigned chunk_size={block};\nconst unsigned char archive_digest[]={{'+','.join(map(str,bytes.fromhex(sha(p))))+'};\nstatic const struct Entry {const wchar_t *path; unsigned long long length;} files[]={\n'+'\n'.join(items)+'\n};\n')
subprocess.run(['cl.exe','/nologo','/EHsc','/O2','/MT','/std:c++17','setup.cpp','/Fe:stub.exe','/link','/MANIFESTUAC:level=\'asInvoker\' uiAccess=\'false\''],check=True)
with dest.open('xb') as out:
 for f in [Path('stub.exe'),p]:
    with f.open('rb') as s:shutil.copyfileobj(s,out)
print(dest.name,len(items),dest.stat().st_size,sha(dest))
subprocess.run([dest,'--verify'],check=True)
