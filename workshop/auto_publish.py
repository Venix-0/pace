#!/usr/bin/env python3
"""Keeps the Steam Workshop item the same as main on GitHub, from a Linux server of the item's owner. Copyright (c) 2026 Venix. MIT licence.

    python3 auto_publish.py setup     asks for the item and the Steam account, then looks every 15 minutes (cron)
    python3 auto_publish.py run       looks now
    python3 auto_publish.py status    what it did last
    python3 auto_publish.py remove    takes it all away, the saved Steam login too

Valve's own SteamCMD asks for the password and the Steam Guard code; this script sees neither. The login SteamCMD saves stays in
~/.pace-publish/steam, which only this user (and root) can read, and goes to nobody but Steam. Needs a 64-bit PC, python3, git, cron and
SteamCMD's 32-bit library (Debian, Ubuntu: sudo dpkg --add-architecture i386; sudo apt update; sudo apt install lib32gcc-s1).

Nothing from the repository is run here: its source is only compiled, by the commands in build.bat. The three programs must come out
as workshop/hashes.txt says, which pack.ps1 writes on the PC they were tested on; if not, nothing is uploaded.
"""
import hashlib, os, re, shlex, shutil, struct, subprocess, sys, tarfile, time, urllib.request
from pathlib import Path

REPO = os.environ.get('PACE_REPO', 'https://github.com/Venix-0/pace.git')
DIR = Path(os.environ.get('PACE_DIR', Path.home() / '.pace-publish'))
LLVM = 'llvm-mingw-20261006-ucrt-ubuntu-22.04-x86_64'
LLVM_URL = f'https://github.com/mstorsjo/llvm-mingw/releases/download/20261006/{LLVM}.tar.xz'
LLVM_HASH = '5f9c6ed95b2d4bdb2869a488c5fd5857fbdabcf288a0aa3eb1da43f6a08d8ab4'
STEAMCMD_URL = 'https://steamcdn-a.akamaihd.net/client/installer/steamcmd_linux.tar.gz'
BUILT = {'pace_x64.dll': 'pace_x64.dll', 'dinput8.dll': 'pace_game.dll', 'pace_helper.exe': 'Pace/pace_helper.exe'}   # build/ -> the item
NOT_FOR_PLAYERS = re.compile(r'(docs|tests|\.github)/|\.git|README\.md$|workshop/(description\.txt|auto_publish\.py)$')


class Wrong(Exception):
    """main itself is not right: not tried again until the next push"""


def log(text):
    line = time.strftime('%Y-%m-%d %H:%M:%S  ') + text
    print(line)
    with open(DIR / 'log.txt', 'a', encoding='utf-8') as f:
        f.write(line + '\n')


def note(name, text=None):
    p = DIR / name
    if text is None:
        return p.read_text(encoding='utf-8').strip() if p.exists() else ''
    p.write_text(text, encoding='utf-8')


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for part in iter(lambda: f.read(1 << 20), b''):
            h.update(part)
    return h.hexdigest()


def fetch(url, to, want=None):
    if want and to.exists() and sha256(to) == want:
        return to
    to.parent.mkdir(parents=True, exist_ok=True)
    part = to.with_name(to.name + '.part')
    with urllib.request.urlopen(url, timeout=60) as r, open(part, 'wb') as f:
        shutil.copyfileobj(r, f)
    if want and sha256(part) != want:
        part.unlink()
        raise RuntimeError(f'{url} is not the file it should be (wrong SHA-256)')
    os.replace(part, to)
    return to


def git(*args):
    r = subprocess.run(['git', '-C', str(DIR / 'repo'), *args], capture_output=True, stdin=subprocess.DEVNULL, timeout=600)
    if r.returncode:
        raise RuntimeError(f'git {args[0]}: {r.stderr.decode(errors="replace").strip()}')
    return r.stdout.decode('utf-8')


def newest():
    r = subprocess.run(['git', 'ls-remote', REPO, 'refs/heads/main'], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=120)
    m = re.match(r'[0-9a-f]{40}\b', r.stdout)
    return m.group(0) if r.returncode == 0 and m else None


def compiler():
    if 'PACE_LLVM' in os.environ:
        return Path(os.environ['PACE_LLVM'])
    home = DIR / 'tools' / LLVM
    if not (home / 'ready').exists():
        log('getting the compiler (84 MB)')
        pack = fetch(LLVM_URL, DIR / 'tools' / 'llvm.tar.xz', LLVM_HASH)
        shutil.rmtree(home, ignore_errors=True)
        with tarfile.open(pack) as t:
            t.extractall(DIR / 'tools')
        (home / 'ready').touch()
        pack.unlink()
    return home


def build(src):
    """the lines of build.bat before its tests, with its three programs and nothing else"""
    llvm = compiler()
    text = (src / 'workshop' / 'pace-build.ps1').read_text(encoding='utf-8')
    base = dict(re.findall(r"^\$(Amd|Intel) = '([^']+)'", text, re.M))
    heads = re.findall(r"@\(\$(Amd|Intel), '(ffx|xess)', '([\w./]+)', '([0-9a-f]{64})'\)", text)
    if len(heads) != 14 or any('..' in h[2] for h in heads):
        raise Wrong('the list of headers in pace-build.ps1 was not understood')
    for who, folder, path, want in heads:
        fetch(f'{base[who]}/{path}', DIR / 'tools' / folder / path, want)
    lines = (src / 'build.bat').read_text(encoding='utf-8').split('if /i not "%~1"=="test"')[0].splitlines()
    names = {'%CC%': 'clang', '%CXX%': 'clang++', '%WINDRES%': 'windres'}
    (src / 'build').mkdir()
    done = 0
    for line in lines:
        m = re.match(r'"(%\w+%)" (.*) \|\| exit /b 1$', line)
        if not m:
            continue
        args = [a.replace('%FFX%', str(DIR / 'tools' / 'ffx')).replace('%XESS%', str(DIR / 'tools' / 'xess')) for a in shlex.split(m.group(2))]
        r = subprocess.run([str(llvm / 'bin' / ('x86_64-w64-mingw32-' + names[m.group(1)])), *args], cwd=src, capture_output=True, stdin=subprocess.DEVNULL, timeout=900,
                           env={**os.environ, 'PATH': f'{llvm / "bin"}{os.pathsep}{os.environ.get("PATH", "")}'})
        if r.returncode:
            raise Wrong('the build failed: ' + r.stderr.decode(errors='replace')[-1500:])
        done += 1
    if done != 5:
        raise Wrong(f'build.bat has {done} steps instead of 5')
    want = {name: h for h, name in re.findall(r'^([0-9a-f]{64})  (\S+)$', (src / 'workshop' / 'hashes.txt').read_text(encoding='utf-8'), re.M)}
    for built, name in BUILT.items():
        got = sha256(src / 'build' / built)
        if got != want.get(name):
            raise Wrong(f'{name} is {got}, not {want.get(name)} as in workshop/hashes.txt: pack.ps1 was not run before the push, or this compiler builds differently')


def pbo(files):
    """a list of names and sizes, then the files, a zero and the SHA-1 of it all"""
    b = b'\0sreV' + bytes(16) + b'prefix\0pace_workshop\0\0'
    for name, data in files:
        b += name.encode() + b'\0' + struct.pack('<5I', 0, 0, 0, 0, len(data))
    b += bytes(21) + b''.join(data for _, data in files)
    return b + b'\0' + hashlib.sha1(b).digest()


def pack(src, item, tracked):
    """the same folder as pack.ps1 makes"""
    shutil.rmtree(item, ignore_errors=True)
    for d in ('addons', 'source', 'Pace', 'licenses'):
        (item / d).mkdir(parents=True)
    text = (src / 'workshop' / 'pack.ps1').read_text(encoding='utf-8')
    base = dict(re.findall(r"^\$(amd|intel) = '([^']+)'", text, re.M))
    vendor = re.findall(r"@\(\"\$(amd|intel)/([\w./-]+)\", '(Pace|licenses)\\([\w.-]+)', '([0-9a-f]{64})'\)", text)
    if len(vendor) != 9:
        raise Wrong('the list of files in pack.ps1 was not understood')
    programs = {str(Path(p)) for p in BUILT.values()}
    for who, path, folder, name, want in vendor:
        shutil.copyfile(fetch(f'{base[who]}/{path}', DIR / 'tools' / 'vendor' / name, want), item / folder / name)
        if name.endswith('.dll'):
            programs.add(str(Path(folder) / name))
    for built, name in BUILT.items():
        shutil.copyfile(src / 'build' / built, item / name)
    for f in tracked:
        p = src / f
        if re.search(r'^(docs|tests)/|^\.|auto_publish', f) or re.match(r'installer/[^/]*\.bat$', f) or not p.is_file() or p.is_symlink():
            continue
        (item / 'source' / f).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, item / 'source' / f)
    for f in ('Check.bat', 'Uninstall.bat', 'NoExcuse.bat', 'noexcuse.ps1', 'pace-build.ps1', 'README.txt', 'mod.cpp'):
        shutil.copyfile(src / 'workshop' / f, item / f)
    for f in ('LICENSE', 'THIRD-PARTY.md'):
        shutil.copyfile(src / f, item / 'licenses' / f'Pace_{f}')
    for p in item.rglob('*'):   # Windows' line ends for what is opened or run there
        if p.is_file() and p.parent.name != 'licenses' and (p.suffix in ('.bat', '.ps1', '.txt') or p.name == 'LICENSE'):
            t = p.read_bytes()
            p.write_bytes((t[3:] if t.startswith(b'\xef\xbb\xbf') else t).replace(b'\r\n', b'\n').replace(b'\n', b'\r\n'))
    addon = src / 'workshop' / 'addon'
    names = sorted(str(p.relative_to(addon)).replace('/', '\\') for p in addon.rglob('*') if p.is_file())
    (item / 'addons' / 'pace_workshop.pbo').write_bytes(pbo([(f, (addon / f.replace('\\', '/')).read_bytes()) for f in names]))
    found = {str(p.relative_to(item)) for p in item.rglob('*') if p.is_file() and p.read_bytes()[:2] == b'MZ'}
    if found != programs:
        raise Wrong(f'the programs in the item are not the ones expected: {sorted(found ^ programs)}')


def steam(*args, ask=False):
    """SteamCMD with a home of its own, so that the saved login stays in our folder. Without ask it cannot wait for a password"""
    env = {**os.environ, 'HOME': str(DIR / 'steam')}
    cmd = [os.environ.get('PACE_STEAMCMD', str(DIR / 'steam' / 'steamcmd.sh')), *args, '+quit']
    if ask:
        return subprocess.run(cmd, env=env).returncode, ''
    r = subprocess.run(cmd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=2400)
    return r.returncode, r.stdout.decode(errors='replace')


def upload(item, change):
    # as Bohemia's Publisher writes it: the item's number for the launcher and servers, the time as .NET's DateTime.ToBinary (UTC)
    ticks = (int(time.time()) + 62135596800) * 10**7 | 1 << 62
    (item / 'meta.cpp').write_text(f'protocol = 1;\npublishedid = {note("id.txt")};\nname = "Pace";\ntimestamp = {ticks};\n', encoding='utf-8')
    change = re.sub(r'["\\{}\r]', '', change).strip()[:4000] or 'Update'
    vdf = DIR / 'item.vdf'
    vdf.write_text(f'"workshopitem"\n{{\n"appid" "107410"\n"publishedfileid" "{note("id.txt")}"\n"contentfolder" "{item}"\n"changenote" "{change}"\n}}\n', encoding='utf-8')
    code, out = steam('+login', note('user.txt'), '+workshop_build_item', str(vdf))
    if code or 'Success.' not in out:
        note('steam.txt', out)
        raise RuntimeError(f'Steam did not take it ({code}), see {DIR / "steam.txt"}. If the login has expired: setup again. Tried again in 15 minutes')


def run():
    try:
        import fcntl
        lock = open(DIR / 'lock', 'w')
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except ImportError:   # not on Windows, where this is only tried out
        pass
    except OSError:
        return 0   # the last one is still at work
    new, last = newest(), note('last.txt')
    if not new or new in (last, note('bad.txt')):
        return 0
    short, repo = new[:7], DIR / 'repo'
    try:
        if not (repo / '.git').exists():
            subprocess.run(['git', 'clone', '--quiet', '--no-checkout', '-c', 'core.symlinks=false', REPO, str(repo)], check=True, stdin=subprocess.DEVNULL, timeout=600)
        git('fetch', '--quiet', '--force', REPO, 'main')
        git('checkout', '--quiet', '--force', '--detach', new)
        git('clean', '-fdxq')
        try:
            changed = [f for f in git('diff', '--name-only', last, new).splitlines() if not NOT_FOR_PLAYERS.match(f)]
        except RuntimeError:
            changed = [new]   # the old one is gone, after a forced push
        if not changed:
            note('last.txt', new)
            log(f'{short} changes nothing for players')
            return 0
        log(f'{short} is new: building')
        build(repo)
        item = DIR / 'item' / '@Pace'
        pack(repo, item, git('ls-files', '-z').split('\0')[:-1])
        log(f'{short} is built and the same as the tested one: uploading')
        upload(item, git('log', '-1', '--format=%B', new))
        note('last.txt', new)
        log(f'{short} is on the Workshop')
        return 0
    except Exception as e:
        if isinstance(e, Wrong):
            note('bad.txt', new)
        log(f'{short} was NOT uploaded: {e}')
        return 1


def cron(line):
    now = subprocess.run(['crontab', '-l'], capture_output=True, text=True).stdout.splitlines()
    now = [x for x in now if '# pace-publish' not in x] + ([line] if line else [])
    subprocess.run(['crontab', '-'], input='\n'.join(now) + '\n', text=True, check=True)


def setup():
    if os.geteuid() == 0:
        sys.exit('Not as root: run it as a normal user, best one made only for this.')
    if os.uname().machine != 'x86_64':
        sys.exit('SteamCMD only runs on 64-bit Intel and AMD processors, not on this one.')
    for p in ('git', 'crontab'):
        if not shutil.which(p):
            sys.exit(f'{p} is not installed.')
    item = re.search(r'(?:^|[?&]id=)(\d{6,20})(?:$|&)', input('The number of the Workshop item, or its link: ').strip())
    user = input('Steam account name (the login name of the account that made the item): ').strip()
    if not item or not re.fullmatch(r'\w+', user):
        sys.exit('That is no item number, or no account name.')
    now = newest()
    if not now:
        sys.exit('GitHub does not answer.')
    DIR.mkdir(exist_ok=True)
    DIR.chmod(0o700)
    (DIR / 'steam').mkdir(exist_ok=True)
    if not (DIR / 'steam' / 'steamcmd.sh').exists():
        with tarfile.open(fetch(STEAMCMD_URL, DIR / 'steam' / 'steamcmd.tar.gz')) as t:
            t.extractall(DIR / 'steam')
    print('\nSteamCMD asks for the password and the Steam Guard code now. They go to Steam only.\n')
    steam('+login', user, ask=True)
    code, out = steam('+login', user)   # once more without a password: the saved login has to do
    if code:
        print(out[-1500:])
        sys.exit('\nThe login does not work without the password. If steamcmd did not start at all, its 32-bit library is missing (see the top of this file).')
    shutil.copyfile(__file__, DIR / 'auto_publish.py')   # what cron runs does not change with the repository
    note('id.txt', item.group(1))
    note('user.txt', user)
    note('last.txt', now)   # what is there now was uploaded by hand
    (DIR / 'bad.txt').unlink(missing_ok=True)
    cron(f'*/15 * * * * {shlex.quote(sys.executable)} {shlex.quote(str(DIR / "auto_publish.py"))} run >/dev/null 2>&1 # pace-publish')
    log(f'set up for item {item.group(1)}; {now[:7]} counts as uploaded, the next push to main is the first')


def main():
    os.umask(0o077)
    what = sys.argv[1] if len(sys.argv) == 2 else ''
    if what == 'setup':
        setup()
    elif what == 'run':
        sys.exit(run())
    elif what == 'status':
        print('\n'.join(note('log.txt').splitlines()[-15:]) or 'Nothing yet.')
    elif what == 'remove':
        cron(None)
        shutil.rmtree(DIR, ignore_errors=True)
        print('Removed. To end the login everywhere: Steam > Settings > Security > Deauthorize all devices.')
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
