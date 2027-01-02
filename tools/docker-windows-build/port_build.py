#!/usr/bin/env python3
"""Run by inside.sh in the Windows build image, never by hand: a port's Windows game built with nothing written for
that port. Everything the build needs is found, not given:

1. The disc: every file of it extracted into /work/disc (once; a file already there at its size is kept). Its boot
   program is the one SYSTEM.CNF names (BOOT2), as on the console.
2. The port: its CMake files read for the cache variables it declares. Given, by what each is:
     <X>_ELF          FILEPATH   the disc's boot program (in /work/disc: the disc's folders next to it, where a port
                                 looks for them by default)
     <X>_HOST_TOOLS   PATH       the engine's host tools built for the container (a cross build needs them)
     <X>_GUI_SUBSYSTEM option    ON (a player's game: no console window)
   each found by its name or, when a port names it otherwise, by its type and its description (the disc's
   executable; built for this machine; without a console window). Everything else keeps the port's own default;
   what one gives with --cmake-arg comes last and wins. Then the port's Windows configure, with the engine's cross toolchain.
3. The build: the port's default targets, and each custom target it declares for packs (a name with "pack").
4. The game folder ($BOZO_OUT): each program at the top of the build (.exe, debug information left out), the packs'
   folder, the files the game reads next to itself that the port names (<X>_SYMBOL_MAP, the boot program), and
   built_from.ini (the port's and the engine's commits).

When it cannot find the disc program's variable, it says so and how to give it (--cmake-arg), and stops.
"""
import glob
import os
import re
import shutil
import subprocess
import sys

SOURCE, ENGINE, WORK = '/source', '/engine', '/work'
OUT = os.environ.get('BOZO_OUT', '/work/out')
DISC = os.path.join(WORK, 'disc')
BUILD = os.path.join(WORK, 'game')
MINGW = os.environ['MINGW_ROOT'] + '/bin/x86_64-w64-mingw32-'


def say(text):
    print(text, flush=True)


def extract_disc(iso):
    """Every file of the disc into /work/disc; the boot program's name (SYSTEM.CNF's BOOT2)."""
    sys.path.insert(0, os.path.join(ENGINE, 'tools', 'native_pack'))
    import ps2_disc
    disc = ps2_disc.Disc(iso)
    done = 0
    try:
        files = [e for e in disc.entries() if not e.is_dir]
        boot = None
        for e in files:
            rel = e.path.replace('\\', '/').split(';')[0].lstrip('/')
            # a name from the disc is data: written only inside disc/ (no '..', no drive, no absolute path, no empty
            # part); a disc naming anything else is refused, nothing written
            parts = rel.split('/')
            if not rel or any(p in ('', '.', '..') or ':' in p or '\0' in p for p in parts):
                raise SystemExit(f'the disc: a file name not allowed ({e.path!r}): stopped')
            dest = os.path.join(DISC, *parts)
            if os.path.commonpath([os.path.realpath(dest), os.path.realpath(DISC)]) != os.path.realpath(DISC):
                raise SystemExit(f'the disc: a file name outside the disc folder ({e.path!r}): stopped')
            if rel.upper() == 'SYSTEM.CNF':
                text = b''.join(disc.image.read_extent(e.lba, e.size)).decode('ascii', 'replace')
                m = re.search(r'BOOT2\s*=\s*cdrom0:\\?([^;\s]+)', text)
                boot = m.group(1) if m else None
            if os.path.isfile(dest) and os.path.getsize(dest) == e.size:
                continue
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with open(dest + '.part', 'wb') as f:
                for chunk in disc.image.read_extent(e.lba, e.size):
                    f.write(chunk)
            os.replace(dest + '.part', dest)
            done += 1
    finally:
        disc.close()
    if not boot:
        raise SystemExit('the disc: no SYSTEM.CNF naming its boot program (BOOT2)')
    # the boot program by the disc's own spelling of its name
    found = [p for p in glob.glob(os.path.join(DISC, '*')) if os.path.basename(p).upper() == boot.upper()]
    if not found:
        raise SystemExit(f'the disc: its boot program {boot} is not on it')
    say(f'the disc: {len(files)} files ({done} extracted now), its boot program {os.path.basename(found[0])}')
    return found[0]


def cache_variables():
    """The cache variables and options the port declares in its CMake files: {name: (type, its description)}."""
    found = {}
    files = [os.path.join(SOURCE, 'CMakeLists.txt')] + glob.glob(os.path.join(SOURCE, 'cmake', '*.cmake'))
    for path in files:
        try:
            text = open(path, encoding='utf-8', errors='replace').read()
        except OSError:
            continue
        for m in re.finditer(r'\bset\(\s*(\w+)\s+(?:"[^"]*"|\S+)\s+CACHE\s+(\w+)\s*(?:"([^"]*)")?', text):
            if m.group(1) not in found or not found[m.group(1)][1]:
                found[m.group(1)] = (m.group(2).upper(), m.group(3) or '')
        for m in re.finditer(r'\boption\(\s*(\w+)\s*(?:"([^"]*)")?', text):
            found.setdefault(m.group(1), ('BOOL', m.group(2) or ''))
    return found


# What each variable is, by its name or, when a port names it otherwise, by its type and its description
def is_elf(name, kind, doc):
    if kind != 'FILEPATH' or name.startswith(('BOZO_', 'CMAKE_')):
        return False
    return name.endswith('_ELF') or (re.search(r'\b(ELF|executable|boot (program|file))\b', doc, re.I) is not None
                                     and re.search(r'\bdisc\b', doc, re.I) is not None)


def is_host_tools(name, kind, doc):
    if kind != 'PATH':
        return False
    return name.endswith('_HOST_TOOLS') or re.search(r'built for this machine|host tools|bozo-recomp', doc, re.I) is not None


def is_gui(name, kind, doc):
    return kind == 'BOOL' and (name.endswith('_GUI_SUBSYSTEM') or re.search(r'without a console window', doc, re.I) is not None)


def main():
    iso = os.environ['BOZO_DISC']
    elf = extract_disc(iso)
    declared = cache_variables()
    args = []
    given = ' '.join(os.environ.get('BOZO_CMAKE_ARGS', '').split())
    elf_vars = [n for n, (t, d) in declared.items() if is_elf(n, t, d)]
    tool_vars = [n for n, (t, d) in declared.items() if is_host_tools(n, t, d)]
    if not elf_vars and '_ELF=' not in given:
        raise SystemExit("the port declares no cache variable for the disc's program (a FILEPATH named <X>_ELF or "
                         "described as the disc's executable): give it with --cmake-arg=-D<ITS NAME>=<path> "
                         "(the disc's files are in the build's folder, disc/)")
    for n in elf_vars:
        args.append(f'-D{n}={elf}')
    for n in tool_vars:
        args.append(f'-D{n}={os.environ["BOZO_HOST_TOOLS"]}')
    for n, (t, d) in declared.items():
        if is_gui(n, t, d):
            args.append(f'-D{n}=ON')
    say('the port asks for: ' + ', '.join(a.split('=')[0][2:] for a in args) + ' (the rest: its own defaults)')
    toolchain = os.path.join(WORK, 'bozo-mingw.cmake')
    with open(toolchain, 'w') as f:
        f.write('set(CMAKE_SYSTEM_NAME Windows)\nset(CMAKE_SYSTEM_PROCESSOR x86_64)\n'
                f'set(CMAKE_C_COMPILER "{MINGW}gcc")\nset(CMAKE_CXX_COMPILER "{MINGW}g++")\n'
                f'set(CMAKE_RC_COMPILER "{MINGW}windres")\nset(CMAKE_AR "{MINGW}ar")\n'
                f'set(CMAKE_RANLIB "{MINGW}ranlib")\nset(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)\n')
    # (02/01/2027) no Python3_EXECUTABLE given to the port: one given here is a choice the engine keeps, so the port's
    # packs ran under the image's CPython; without it the engine gives the port its PyPy (cmake/build_python.cmake)
    configure = (['cmake', '-S', SOURCE, '-B', BUILD, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                  f'--toolchain={toolchain}', f'-DBOZO_ENGINE_DIR={ENGINE}', '-DBOZO_BUILD_TOOLS=OFF',
                  '-DBUILD_TESTING=OFF',
                  f'-DBOZO_FFMPEG_ROOT={os.environ["BOZO_FFMPEG_ROOT"]}'] + args +
                 os.environ.get('BOZO_FETCH_ARGS', '').split() + os.environ.get('BOZO_CMAKE_ARGS', '').split())
    log = open(os.path.join(WORK, 'game-configure.log'), 'w')
    if subprocess.run(configure, stdout=log, stderr=subprocess.STDOUT).returncode != 0:
        log.close()
        say(''.join(open(os.path.join(WORK, 'game-configure.log')).readlines()[-40:]))
        raise SystemExit("the port's configure failed")
    log.close()
    # the port's default targets, and its packs' targets (custom targets not built by default)
    text = ''.join(open(p, encoding='utf-8', errors='replace').read()
                   for p in [os.path.join(SOURCE, 'CMakeLists.txt')] + glob.glob(os.path.join(SOURCE, 'cmake', '*.cmake')))
    packs = sorted(set(m.group(1) for m in re.finditer(r'add_custom_target\(\s*(\w*pack\w*)', text)))
    jobs = os.environ.get('BOZO_JOBS', str(os.cpu_count()))
    say(f'the game' + (f' and its packs ({", ".join(packs)})' if packs else '') + f' ({jobs} jobs)')
    log = open(os.path.join(WORK, 'game-build.log'), 'w')
    for targets in (['all'], packs):
        if not targets:
            continue
        cmd = ['cmake', '--build', BUILD, '-j', jobs, '--target'] + targets
        if subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT).returncode != 0:
            log.close()
            lines = open(os.path.join(WORK, 'game-build.log'), errors='replace').readlines()
            say(''.join([l for l in lines if 'error' in l.lower()][:20] + lines[-20:]))
            raise SystemExit("the port's build failed")
    log.close()
    # the game folder
    os.makedirs(OUT, exist_ok=True)
    exes = [p for p in glob.glob(os.path.join(BUILD, '*.exe'))]
    if not exes:
        raise SystemExit('the build made no program (.exe) at its top')
    for p in exes:
        dest = os.path.join(OUT, os.path.basename(p))
        subprocess.run([MINGW + 'strip', '--strip-debug', '-o', dest + '.part', p], check=True)
        os.replace(dest + '.part', dest)

    def put(src, dest):
        if os.path.isfile(src) and not (os.path.isfile(dest) and subprocess.run(['cmp', '-s', src, dest]).returncode == 0):
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            shutil.copy2(src, dest)
    if os.path.isdir(os.path.join(BUILD, 'packs')):
        for f in os.listdir(os.path.join(BUILD, 'packs')):
            put(os.path.join(BUILD, 'packs', f), os.path.join(OUT, 'packs', f))
    cache = dict(re.findall(r'^(\w+):\w+=(.*)$', open(os.path.join(BUILD, 'CMakeCache.txt')).read(), re.M))
    for n, v in cache.items():
        if n.endswith('_SYMBOL_MAP') and v and os.path.isfile(v):
            put(v, os.path.join(OUT, os.path.basename(v)))
    put(elf, os.path.join(OUT, os.path.basename(elf)))
    with open(os.path.join(OUT, 'built_from.ini'), 'w') as f:
        f.write('# The code this game folder was built from (BozoEngine docker-windows-build).\nversion = dev\n'
                f'commit = {os.environ.get("BOZO_SOURCE_COMMIT", "unknown")}\n'
                f'engine_commit = {os.environ.get("BOZO_ENGINE_COMMIT", "unknown")}\n')
    say(f'built: {", ".join(os.path.basename(p) for p in exes)} ({os.path.getsize(exes[0]) >> 20} MB)'
        + (', packs' if os.path.isdir(os.path.join(OUT, 'packs')) else ''))


if __name__ == '__main__':
    main()
