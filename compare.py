"""Compare two trusted Windows Blood compilers on one upstream application."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import time


def digest(data):
    return hashlib.sha256(data).hexdigest()


def file_hash(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def snapshot(root):
    return {p.relative_to(root).as_posix(): p.read_bytes()
            for p in sorted(root.rglob('*.blood')) if p.is_file()}


def manifest(files):
    return {name: digest(data) for name, data in files.items()}


def run(cmd, cwd, env):
    start = time.perf_counter_ns()
    result = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=240)
    elapsed = (time.perf_counter_ns() - start) / 1e6
    if result.returncode:
        raise RuntimeError(f'{cmd[0]} exited {result.returncode}: {result.stderr[-1500:]!r}')
    return result, elapsed


def check(app, data, result):
    if result.stderr:
        raise ValueError(f'unexpected stderr: {result.stderr[:200]!r}')
    if app == 'btoml':
        ok = result.stdout.replace(b'\r\n', b'\n') == b'15\n'
    elif app == 'bhash':
        ok = result.stdout.split() == [digest(data).encode(), b'input.txt']
    elif app == 'bsort':
        # Compare every record, including duplicates, allowing Windows newlines.
        expected = b''.join(sorted(data.splitlines(keepends=True)))
        ok = result.stdout.replace(b'\r\n', b'\n') == expected
    else:
        ok = result.stdout.split() == [str(n).encode() for n in
                                      (data.count(b'\n'), len(data.split()), len(data))] + [b'input.txt']
    if not ok:
        raise ValueError(f'{app} output does not match reference: {result.stdout[:100]!r}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('upstream', 'std', 'sdk', 'checkout', 'out'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--app', choices=('bwc', 'bsort', 'bhash', 'btoml'), required=True)
    parser.add_argument('--builds', type=int, default=6)
    parser.add_argument('--runs', type=int, default=24)
    args = parser.parse_args()
    if any(n < 2 or n % 2 for n in (args.builds, args.runs)):
        parser.error('use even counts of at least two for balanced order')
    out = args.out.resolve()
    sdk = args.sdk.resolve()
    app = args.app
    files = snapshot(args.checkout / 'apps' / app)
    if 'package.blood' not in files or 'main.blood' not in files:
        parser.error('checkout must contain the upstream app')
    if app == 'btoml':
        dep = snapshot(args.checkout / 'pkg/toml')
        if 'package.blood' not in dep:
            parser.error('checkout must contain pkg/toml')
        files = {f'apps/btoml/{k}': v for k, v in files.items()}
        files.update({f'pkg/toml/{k}': v for k, v in dep.items()})
        files['workspace.blood'] = b'Workspace { members: ["pkg/toml", "apps/btoml"] }\n'
    compilers = {'upstream': (args.upstream.resolve(), args.std.resolve()),
                 'rabbit': (sdk / 'bin/rabbitblood.exe', sdk / 'share/blood/std-store')}
    tool = sdk / 'bin/rabbit-toolchain/clang.exe'
    env = {k: v for k, v in os.environ.items() if k.upper() in
           ('SYSTEMROOT', 'WINDIR', 'SYSTEMDRIVE', 'COMSPEC', 'PATHEXT',
            'PROCESSOR_ARCHITECTURE', 'NUMBER_OF_PROCESSORS')}
    env.update(PATH=env['SYSTEMROOT'] + r'\System32', BLOOD_JOBS='4', BLOOD_THREADS='8',
               BLOOD_CC=str(tool), LIB=str(tool.parent / 'lib'))
    out.mkdir(parents=True)
    data = b''.join(f'station-{i * 27113 % 40000:05d} {i % 17:02d}\n'.encode()
                    for i in range(80000))
    if app == 'btoml':
        data = b'[readings]\n' + b''.join(f's{i:05d} = {i % 17}\n'.encode() for i in range(4096))
    (out / 'input.txt').write_bytes(data)
    flags = ['--self-profile', 'build', app + '.main', '--release', '--opt', '3', '-o', 'app.exe']
    operands = (['-l', '-w', '-c'] if app == 'bwc' else []) + ['input.txt']
    if app == 'bhash':
        operands = ['--sha256', 'input.txt']
    if app == 'btoml':
        operands = ['--get', 'readings.s04095', 'input.txt']
    info = dict(app=app, flags=flags, operands=operands, jobs=4, threads=8, builds=args.builds,
                runs=args.runs, clang=file_hash(tool), sources=manifest(files), input=digest(data))
    for label, (compiler, std) in compilers.items():
        stores = {p.relative_to(std).as_posix(): file_hash(p) for p in sorted(std.rglob('*')) if p.is_file()}
        if not stores:
            raise ValueError(f'missing std-store for {label}')
        info[label] = dict(compiler=file_hash(compiler), std=stores)
    (out / 'inputs.json').write_text(json.dumps(info, indent=2), encoding='utf8')
    programs = {}
    timings = {}
    reference = None
    names = list(compilers)
    with (out / 'trials.jsonl').open('x', encoding='utf8') as log:
        for phase, count in [('build', args.builds), ('run', args.runs)]:
            for i in range(count):
                for position, label in enumerate(names if i % 2 == 0 else names[::-1]):
                    row = dict(phase=phase, trial=i, position=position, compiler=label)
                    if phase == 'build':
                        compiler, std = compilers[label]
                        job = out / f'{label}-{i}'
                        src = job / 'src'
                        for folder in ('src/.git', 'tmp', 'local', 'home', 'cache'):
                            (job / folder).mkdir(parents=True)
                        for path, content in files.items():
                            (src / path).parent.mkdir(parents=True, exist_ok=True)
                            (src / path).write_bytes(content)
                        e = dict(env, TEMP=str(job / 'tmp'), TMP=str(job / 'tmp'),
                                 USERPROFILE=str(job / 'home'), LOCALAPPDATA=str(job / 'local'),
                                 BLOOD_DB=str(job / 'db'), BLOOD_CACHE_DIR=str(job / 'cache'),
                                 BLOOD_STD_STORE=str(std))
                        build, row['ms'] = run([compiler, *flags], src, e)
                        (job / 'profile.log').write_bytes(build.stderr + build.stdout)
                        hit = re.search(rb'objs: compiled=(\d+) local=(\d+) backing=(\d+) host=(\d+)', build.stderr)
                        if not hit or int(hit[2]) or int(hit[4]):
                            raise ValueError('missing profile or unexpected local/host cache hit')
                        row.update(compiled=int(hit[1]), backing=int(hit[3]))
                        if snapshot(src) != files:
                            raise ValueError('application source changed during build')
                        programs[label] = (src / 'app.exe', e, file_hash(src / 'app.exe'))
                    exe, e, row['exe'] = programs[label]
                    result, elapsed = run([exe, *operands], out, e)
                    if phase == 'run':
                        row['ms'] = elapsed
                    check(app, data, result)
                    row['stdout'] = digest(result.stdout)
                    if reference is None:
                        reference = row['stdout']
                    if row['stdout'] != reference or file_hash(out / 'input.txt') != info['input']:
                        raise ValueError('variant output or input differs')
                    print(json.dumps(row), file=log, flush=True)
                    timings.setdefault((phase, label), []).append(row['ms'])
    for key, times in timings.items():
        print(*key, f'n={len(times)} median={statistics.median(times):.3f} ms '
              f'sample_sd={statistics.stdev(times):.3f} ms')


if __name__ == '__main__':
    main()
