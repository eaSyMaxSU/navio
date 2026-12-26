#!/usr/bin/env python3
"""python3 tests/pty_navio.py [--bench] /path/to/navio (Linux, Bash 4+, Zsh)."""

import argparse
import fcntl
import os
from pathlib import Path
import pty
import re
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
from time import monotonic

ROOT = Path(__file__).resolve().parents[1]
SHOW = b'\033[?25h'
HIDE = b'\033[?25l'
CSI = re.compile(rb'\x1b\[[?0-9;]*[A-Za-z]')


def controlling_tty():
    os.setsid()
    fcntl.ioctl(2, termios.TIOCSCTTY, 0)


class Session:
    """Keep the slave open to compare terminal settings after child exit."""

    def __init__(self, binary, data=None, *, directory=None, history=None, shell=None, env=None):
        self.master, self.slave = pty.openpty()
        self.resize(24, 80)
        self.original = termios.tcgetattr(self.slave)
        self.pending = b''
        self.out = tempfile.TemporaryFile()
        with tempfile.TemporaryFile() as src:
            if data is not None:
                src.write(data)
                src.seek(0)
            args = shell or [binary]
            if directory:
                args += ['-dir', directory]
            elif history is True:
                args += ['-hist']
            elif history:
                args += ['-hist', history]
            self.start = monotonic()
            self.proc = subprocess.Popen(
                args, stdin=src if data is not None else self.slave,
                stdout=self.slave if shell else self.out, stderr=self.slave,
                preexec_fn=controlling_tty, env=env, cwd=env['HOME'] if env else None)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        if self.proc.poll() is None:
            self.proc.kill()
        self.out.close()
        os.close(self.master)
        os.close(self.slave)
        self.proc.wait(timeout=5)

    def resize(self, rows, cols):
        fcntl.ioctl(self.slave, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))

    def send(self, keys):
        while keys:
            keys = keys[os.write(self.master, keys):]

    def until(self, token, deadline=None):
        deadline = deadline or monotonic() + 10
        while token not in self.pending:
            remaining = deadline - monotonic()
            if remaining <= 0 or not select.select([self.master], [], [], remaining)[0]:
                raise AssertionError(f'missing {token!r}, exit={self.proc.poll()}: {self.pending[-500:]!r}')
            self.pending += os.read(self.master, 65536)
        before, _, self.pending = self.pending.partition(token)
        return before

    def frame(self, expected=None):
        # A query echo may still show the previous asynchronous result set.
        deadline = monotonic() + 10
        lines = None
        while True:
            try:
                self.until(HIDE, deadline)
                raw = self.until(SHOW, deadline)
            except AssertionError as error:
                raise AssertionError(f'expected {expected!r}, last frame {lines!r}') from error
            lines = [line.lstrip(b' ') for line in CSI.sub(b'', raw).strip(b'\r').split(b'\r\n')]
            if expected is None or lines == expected:
                return raw

    def finish(self, keys, status=1, outputs=(b'',)):
        self.send(keys)
        cleanup = self.until(b'\0338') + self.until(SHOW)
        rc = self.proc.wait(timeout=10)
        assert rc == status, (rc, status)
        assert termios.tcgetattr(self.master) == self.original, 'terminal settings not restored'
        assert b'\033[J' in cleanup and b'\0338' in cleanup, cleanup
        self.out.seek(0)
        actual = self.out.read()
        assert actual in outputs, actual[:200]


def keyboard(binary):
    with Session(binary, b'one\ntwo\nthree\n') as t:
        t.frame([b'search', b'one', b'two', b'three'])
        assert not termios.tcgetattr(t.slave)[3] & (termios.ECHO | termios.ICANON | termios.ISIG)
        for key, name in [(b'\033[A', b'three'), (b'\016', b'one'),
                          (b'\020', b'three'), (b'\033[B', b'one'), (b'\016', b'two')]:
            t.send(key)
            assert b'\033[7m' + name in t.frame()
        t.resize(3, 12)
        t.frame([b'search', b'two'])
        t.finish(b'\n', 0, (b'two\n',))

    for key in (b'\003', b'\033', None):
        with Session(binary, b'item\n') as t:
            t.frame()
            if key is None:
                t.proc.send_signal(signal.SIGTERM)
                t.finish(b'', -signal.SIGTERM)
            else:
                t.finish(key)

    with Session(binary, b'\n\r\n') as t:
        t.frame([b'search', b'No items'])
        t.finish(b'\r')
    with Session(binary, b'alpha\nbeta/test\n') as t:
        t.frame()
        t.send(b'\xff\033[1;5Cbeta/wrong')
        t.frame([b'beta/wrong', b'No matches'])
        t.send(b'\027')
        assert b'\033[1m' in t.frame([b'beta/', b'beta/test'])
        t.send(b'\027alpha')
        t.frame([b'alpha', b'alpha'])
        t.send(b'\025')
        t.frame([b'search', b'alpha', b'beta/test'])
        t.send(b'xyz')
        t.frame([b'xyz', b'No matches'])
        t.finish(b'\r')

    with Session(binary, b'common\n' * 20000 + b'unique\n') as t:
        t.frame()
        t.send(b'common\025' * 40 + b'uniqqx')
        t.frame([b'uniqqx', b'No matches'])
        t.send(b'\177\010')
        t.frame([b'uniq', b'unique'])
        t.finish(b'\r', 0, (b'unique\n',))
    with Session(binary, b'old\nnew\n') as t:
        t.frame()
        t.finish(b'new\r', 0, (b'new\n',))


def candidates(binary, root):
    unsafe = b'a\033]0;title\007\t\xffb'
    with Session(binary, b'\r\n' + unsafe + b'\r\r\nlast') as t:
        raw = t.frame([b'search', b'a ]0;title   b', b'last'])
        assert b'\033]' not in raw and b'\007' not in raw
        t.finish(b'\r', 0, (unsafe + b'\n',))
    with Session(binary, b'x' * 4095 + b'\r\n' + b'y' * 70000 + b'\nend') as t:
        t.until(b'1 input line exceeded 4095 bytes')
        dots = '…'.encode()
        t.frame([b'search', dots + b'x' * 77, dots + b'y' * 77, b'end'])
        t.finish(b'\016\r', 0, (b'y' * 4095 + b'\n',))
    with Session(binary, b'a' * 254 + b'\n') as t:
        t.frame()
        t.send(b'a' * 254 + b'bcdef')
        t.frame([b'a' * 77 + b'b', b'No matches'])
        t.send(b'\177')
        t.frame([b'a' * 78, dots + b'a' * 77])
        t.finish(b'\r', 0, (b'a' * 254 + b'\n',))

    (root / 'project space' / 'nested').mkdir(parents=True)
    (root / '.hidden').mkdir()
    (root / 'file').touch()
    for name, target in [('alias', 'project space'), ('bad', 'missing'), ('link', 'file')]:
        (root / name).symlink_to(target)
    odd = b'odd\xffname'
    os.mkdir(os.fsencode(root) + b'/' + odd)
    with Session(binary, directory=root) as t:
        raw = t.frame()
        rows = CSI.sub(b'', raw).split(b'\r\n')[1:]
        assert sorted(row.strip() for row in rows) == [b'alias', b'odd name', b'project space'], rows
        t.send(b'odd')
        t.frame([b'odd', b'odd name'])
        t.finish(b'\r', 0, (odd + b'\n',))


def history_mode(binary, root):
    hist = root / 'mixed.history'
    hist.write_bytes(
        b': 1700000000:0;echo first\n'
        b'#1700000001\n'
        b'  echo first\n'
        b'#+1700000002\n'
        b'echo tcsh_cmd\n'
        b': 1700000003:0;echo zsh_cmd\n'
        b'#1700000004\n'
        b'echo first\n'
    )
    with Session(binary, history=hist) as t:
        t.frame([b'search', b'echo first', b'echo zsh_cmd', b'echo tcsh_cmd'])
        t.finish(b'\016\r', 0, (b'echo zsh_cmd\n',))

    with Session(binary, b'\t alpha\n  beta\n\t alpha\n', history=True) as t:
        t.frame([b'search', b'alpha', b'beta'])
        t.finish(b'\016\r', 0, (b'beta\n',))

    # Commands can share the entire scoring window without being duplicates.
    prefix = b'x' * 4095
    with Session(binary, prefix + b'A\n' + prefix + b'B\n', history=True) as t:
        t.frame()
        t.finish(b'\016\r', 0, (prefix + b'B\n',))

    hist.write_bytes(b'echo literal\\\\\necho next\n')
    with Session(binary, history=hist) as t:
        t.frame([b'search', b'echo next', b'echo literal\\\\'])
        t.finish(b'\r', 0, (b'echo next\n',))

    for nl in (b'\n', b'\r\n'):
        hist.write_bytes(b'#1700000001\nold\n#1700000002\nprintf "one\ntwo"\n'.replace(b'\n', nl))
        with Session(binary, history=hist) as t:
            t.frame([b'search', b'printf "one two"', b'old'])
            t.finish(b'\r', 0, (b'printf "one\ntwo"\n',))

    # Let Zsh encode both embedded newlines and its internal Meta bytes.
    command = 'echo 你好\\\necho next\n#123'.encode()
    subprocess.run(['zsh', '-fi', '-c', 'SAVEHIST=10; setopt extended_history; '
                    'print -sr -- "$2"; fc -W "$1"', 'zsh', hist, command], check=True)
    with Session(binary, history=hist) as t:
        t.frame()
        t.finish(b'\r', 0, (command + b'\n',))

    proc = subprocess.run([binary, '-hist', str(root / 'no_such_history')],
                          stdin=subprocess.DEVNULL, capture_output=True)
    assert proc.returncode == 2 and b'cannot read history' in proc.stderr, (proc.returncode, proc.stderr)


def integration(binary, home, name):
    home.mkdir()
    (home / 'navio').symlink_to(binary)
    (home / 'proj' / 'project space').mkdir(parents=True)
    entry = b'echo sentinel > ran'
    (home / 'seed').write_bytes(entry + b'\n')
    prompt = b'navio-test> '
    env = dict(HOME=str(home), PATH=f'{home}:{os.environ["PATH"]}', TERM='xterm',
               PS1=prompt.decode(), LC_ALL='C', INPUTRC='/dev/null')
    # A readable but unwritable file cannot contain the new session entry.
    stale = home / 'stale'
    stale.write_bytes(b'old command\n')
    stale.chmod(0o444)
    if not os.access(stale, os.W_OK):
        env['HISTFILE'] = str(stale)
    bash = name == 'bash'
    shell = ['bash', '--norc', '--noprofile', '-i'] if bash else ['zsh', '-fi']
    with Session(binary, shell=shell, env=env) as t:
        t.until(prompt)
        t.send(b'source "' + os.fsencode(ROOT / 'scripts' / ('navio.' + name)) + b'"\r')
        t.until(prompt)
        t.send(b'history -r seed\r' if bash else b'fc -R seed\r')
        t.until(prompt)
        for key in (b'nh\r', b'\022'):
            t.send(key)
            t.frame()
            t.send(b'sentinel')
            t.frame([b'sentinel', entry])
            t.send(b'\r')
            t.until(b'\0338')
            t.until(entry)
            if bash and key == b'nh\r':
                t.until(prompt)  # Bash nh prints instead of prefilling.
            else:
                t.send(b'edited\r')
                t.until(prompt)
                edited = home / 'ranedited'
                assert edited.read_bytes() == b'sentinel\n'
                edited.unlink()
                # Reload only the original command for the next selection.
                if name == 'zsh' and key == b'nh\r':
                    t.send(b'fc -p; fc -R seed\r')
                    t.until(prompt)
            assert not (home / 'ran').exists(), 'selection executed automatically'

        # A literal command that looks like a Zsh header. Only plain Zsh
        # escapes the colon; the two shell widgets should show the same text.
        saved = b': 123:0;echo stored'
        (home / 'saved').write_bytes((b'' if bash else b'\\') + saved + b'\n')
        t.send(b'HISTFILE=$HOME/saved\r')
        t.until(prompt)
        t.send(b'\022')
        t.frame()
        t.send(b'123:0;')
        t.frame([b'123:0;', saved])
        t.send(b'\r')
        t.until(b'\0338')
        t.until(saved)
        t.send(b'\025pj\r')
        t.frame([b'search', b'project space'])
        t.send(b'\r')
        t.until(prompt)
        t.send(b'pwd\r')
        t.until(os.fsencode(home / 'proj' / 'project space'))
        t.send(b'exit\r')
        assert t.proc.wait(timeout=10) == 0


def benchmark(binary):
    if not sys.platform.startswith('linux'):
        raise SystemExit('--bench requires Linux /proc')
    # The first row disappears only after scoring, not on query echo.
    rows = [b'git checkout main'] + [b'git checkout project-%06d' % i for i in range(99999)]
    for n in (50000, 100000):
        data = b'\n'.join(rows[:n]) + b'\n'
        with Session(binary, data) as t:
            t.frame([b'search'] + rows[:9])
            first = monotonic() - t.start
            start = monotonic()
            t.send(b'gcp')
            t.frame([b'gcp'] + rows[1:10])
            query = monotonic() - start
            status = Path(f'/proc/{t.proc.pid}/status').read_text()
            peak = re.search(r'VmHWM:\s+(\d+)', status).group(1)
            t.finish(b'\003')
            print(f'{n}: first_frame={first*1000:.2f} ms query={query*1000:.2f} ms peak_RSS={peak} KiB')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('--bench', action='store_true')
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    if args.bench:
        benchmark(binary)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            keyboard(binary)
            candidates(binary, Path(tmp))
            history_mode(binary, Path(tmp))
            for name in ('bash', 'zsh'):
                integration(binary, Path(tmp) / name, name)
        print('PASS: PTY selection, cleanup, input, history, directories, Bash and Zsh')
