"""Build a native CPython module from a trusted Blood package's generated C header."""
import argparse
import keyword
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

NAME = r'[A-Za-z_][A-Za-z_0-9]*'
TYPES = {'float': ('number', 'double', 32), 'double': ('number', 'double', 64)}
for bits, ctype in [(8,'char'), (16,'short'), (32,'int'), (64,'long long')]:
    TYPES[f'int{bits}_t'] = ('signed', 'long long', bits)
    TYPES[f'uint{bits}_t'] = ('unsigned', 'unsigned long long', bits)

PROLOGUE = '''typedef unsigned long long size_t;
typedef struct {const char *name; void *(*call)(void *,void *);} Binding;
extern void *rbpy_init(const char *,Binding *,int);
extern int rbpy_arity(void *,int);
extern int rbpy_trapped(void);
extern int rbpy_buffer(void *,int,const unsigned char **,size_t *,void **);
extern void rbpy_release(void *);
extern int rbpy_signed(void *,int,int,long long *);
extern int rbpy_unsigned(void *,int,int,unsigned long long *);
extern int rbpy_number(void *,int,double *);
extern void *rbpy_out_number(double);
extern void *rbpy_out_signed(long long);
extern void *rbpy_out_unsigned(unsigned long long);
'''
for bits, ctype in [(8,'char'), (16,'short'), (32,'int'), (64,'long long')]:
    PROLOGUE += f'typedef signed {ctype} int{bits}_t;\ntypedef unsigned {ctype} uint{bits}_t;\n'


def render(header, module):
    if not re.fullmatch(NAME, module) or keyword.iskeyword(module) or len(module)>64:
        raise ValueError('Use an ASCII Python identifier of at most 64 characters')
    prefix, found, _ = header.partition('/* Embedding runtime:')
    if not found:
        raise ValueError('Unrecognized Blood header version')
    prefix = re.sub(r'/\*.*?\*/', '', prefix, flags=re.S)
    code = [PROLOGUE]
    names, stubs = [], []
    for line in prefix.splitlines():
        line = line.strip()
        if not line.startswith('extern ') or line == 'extern "C" {':
            continue
        m = re.fullmatch(rf'extern ({NAME}) ({NAME})\(([^()]*)\);',line)
        if not m or m[1] not in TYPES:
            raise ValueError('Unsupported export: '+line)
        ret,name,args = m.groups()
        if name in names or name.startswith(('rbpy_','__')) or keyword.iskeyword(name):
            raise ValueError('Invalid or reserved function name: '+name)
        fields = [] if args in ('','void') else [x.strip() for x in args.split(',')]
        setup, call, decl = [], [], []
        handles, cleanup, hints = [], [], []
        i = 0
        while fields:
            param = fields.pop(0)
            match = re.fullmatch(rf'const uint8_t \*({NAME})_ptr',param)
            if match and fields and fields[0] == f'size_t {match[1]}_len':
                fields.pop(0)
                decl.extend(['const uint8_t *','size_t'])
                handles.append(f'void *h{i}=0;')
                setup.append(f'const uint8_t *a{i}; size_t n{i}; if(!rbpy_buffer(args,{i},&a{i},&n{i},&h{i})) goto done;')
                cleanup.append(f'rbpy_release(h{i});')
                hints.append(f'arg{i}: bytes | bytearray | memoryview')
                call.extend([f'a{i}',f'n{i}'])
            else:
                scalar = re.fullmatch(rf'({NAME}) {NAME}',param)
                if not scalar or scalar[1] not in TYPES:
                    raise ValueError(f'Unsupported parameter of {name}: {param}')
                t = scalar[1]
                kind,wide,bits = TYPES[t]
                width = '' if kind=='number' else f'{bits},'
                decl.append(t)
                setup.append(f'{wide} a{i}; if(!rbpy_{kind}(args,{i},{width}&a{i})) goto done;')
                hints.append(f'arg{i}: '+('float' if kind=='number' else 'int'))
                call.append(f'({t})a{i}')
            i += 1
        code.extend([f'__declspec(dllimport) {ret} {name}({", ".join(decl) or "void"});',
                     f'static void *rbpy_wrap{len(names)}(void *self,void *args) {{',
                     f'if(!rbpy_arity(args,{i})) return 0;', 'void *out=0;', *handles, *setup,
                     f'{ret} result={name}({", ".join(call)});',
                     f'if(!rbpy_trapped()) out=rbpy_out_{TYPES[ret][0]}(result);',
                     'done:', *reversed(cleanup), 'return out;', '}'])
        if hints: hints.append('/')
        result_type='float' if TYPES[ret][0]=='number' else 'int'
        stubs.append(f'def {name}({", ".join(hints)}) -> {result_type}: ...')
        names.append(name)
    if not 1 <= len(names) <= 256:
        raise ValueError('Expected 1 to 256 exported functions')
    code.append('static Binding table[] = {')
    code.extend(f'{{"{name}",rbpy_wrap{i}}},' for i,name in enumerate(names))
    code.extend(['};',f'__declspec(dllexport) void *PyInit_{module}(void) {{ return rbpy_init("{module}",table,{len(names)}); }}'])
    return '\n'.join(code)+'\n',names,'\n'.join(stubs)+'\n'


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('project',type=Path)
    p.add_argument('entry',help='Blood namespace, e.g. rabbit')
    p.add_argument('--name',required=True)
    p.add_argument('--out',type=Path,required=True,help='new output folder')
    a = p.parse_args()
    if sys.platform!='win32' or sys.implementation.name!='cpython' or sys.version_info<(3,11) or struct.calcsize('P')!=8:
        p.error('Expected x64 CPython 3.11+ for Windows')
    if not re.fullmatch(NAME,a.name) or keyword.iskeyword(a.name) or len(a.name)>64 or not re.fullmatch(NAME+r'(?:\.'+NAME+r')*',a.entry):
        p.error('Invalid module name or namespace')
    root=Path(__file__).resolve().parents[1]
    tools=root/'bin/rabbit-toolchain'
    project=a.project.resolve(strict=True)
    out=a.out.absolute()
    if out.exists() or out.is_symlink() or not out.parent.is_dir():
        p.error('Choose a new output folder under an existing directory')
    pylib=Path(sys.base_prefix)/'libs/python3.lib'
    if not pylib.is_file():
        p.error('The CPython installation needs libs/python3.lib')
    with tempfile.TemporaryDirectory(prefix='rbpy-',dir=out.parent) as td:
        work=Path(td)
        dist=work/'module'
        dist.mkdir()
        stem=a.name+'_blood'
        dll=dist/(stem+'.dll')
        header=work/'exports.h'
        subprocess.run([root/'bin/rabbitblood.exe','build',a.entry,'--release','--emit','cdylib',
                        '--emit-header',header,'-o',dll],cwd=project,check=True)
        code,names,stubs=render(header.read_text(encoding='utf8'),a.name)
        (work/'bindings.c').write_text(code,encoding='ascii')
        subprocess.run([tools/'clang.exe','-O2','-c','-ffreestanding','bindings.c','-o','bindings.obj'],cwd=work,check=True)
        subprocess.run([tools/'lld-link.exe','/dll','/machine:x64','/out:'+str(dist/(a.name+'.pyd')),
                        '/libpath:'+str(tools/'lib'),'/implib:'+str(work/'import.lib'),
                        'bindings.obj',tools/'rbpython.obj',pylib,dist/(stem+'.lib'),'kernel32.lib'],cwd=work,check=True)
        shutil.copyfile(root/'bin/vcruntime140.dll',dist/'vcruntime140.dll')
        for f in list(dist.iterdir()):
            if f.suffix not in ('.pyd','.dll'):
                f.rename(work/f.name)
        (dist/(a.name+'.pyi')).write_text(stubs,encoding='ascii')
        dist.rename(out)
    print(f'Built {a.name} in {out} with '+', '.join(names))


if __name__ == '__main__':
    main()
