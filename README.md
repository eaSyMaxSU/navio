# Navio

Navio is a small terminal fuzzy selector for two shell workflows:

- editable Bash/Zsh history search
- one-level project directory selection

The Blood rewrite targets Rocky Linux 9 x86_64 and macOS 15+ arm64. The
[v3.4.0 C release](https://github.com/eaSyMaxSU/navio/releases/tag/v3.4.0)
remains the stable version while the rewrite is being tested.

## Install a prebuilt binary

Download your platform's binary and `SHA256SUMS` from the same release into
an empty directory. Run the corresponding commands there. The Linux binary
is static and needs no extra packages or root access on Rocky Linux 9.

Linux x86_64:

```sh
sha256sum --ignore-missing -c SHA256SUMS &&
  install -Dm755 navio_linux_x86_64 "$HOME/.local/bin/navio"
```

macOS arm64:

```sh
grep '  navio_macos_arm64$' SHA256SUMS | shasum -a 256 -c - &&
  mkdir -p "$HOME/.local/bin" &&
  install -m755 navio_macos_arm64 "$HOME/.local/bin/navio"
```

Add `export PATH="$HOME/.local/bin:$PATH"` to your shell startup file before
the shell integration. To roll back, repeat the installation with the binary
and checksums from v3.4.0.

## Build and test

The Blood targets download and verify Blood 0.0.23 using `curl`, `shasum`
and `tar`. Build Linux on a glibc x86_64 host with Clang 19, LLD 19 and
`musl-dev` (on Debian, `export PATH=/usr/lib/llvm-19/bin:$PATH`). Build
macOS on Apple silicon with Xcode command line tools. Tests use a C compiler,
Python 3, Bash and Zsh. The sanitizer also needs the Clang runtime.

```sh
make linux-x86_64       # build_linux_x86_64/navio (generic CPU, static musl)
make macos-arm64        # build/navio_macos_arm64 (ad hoc signed)
make test-blood         # Fuzz, compare with C and exercise real terminals
make test-blood-tsan    # ThreadSanitizer on Linux
make bench-blood        # Compare local C and Blood on 50k/100k histories
make test-linux-compat  # Test the stripped Linux binary in Docker and QEMU
```

The C reference still builds with `make` (native) or `make linux-c` (Docker).
Use `make test`, `make test-tsan`, `make fuzz` and `make test-valgrind` for C.

For packaging, bring both tested files to the paths above on one host and
run `make release`. It copies them into `release/` and writes `SHA256SUMS`
without rebuilding. Before promotion, download all three prerelease assets
into `download/` and run these checks on Linux with Docker, binutils, curl,
bsdtar and `qemu-system-x86_64`. The VM uses a Rocky 9 kernel and a Nehalem
CPU without AVX2. Neither test installs packages in the guest.

```sh
(cd download && sha256sum -c SHA256SUMS) &&
  make test-linux-compat LINUX_BIN=download/navio_linux_x86_64
```

## Command Line

Select from piped lines:

```sh
printf '%s\n' alpha beta gamma | navio
```

Select an immediate child directory:

```sh
navio -dir "$HOME/proj"
```

Directory mode includes normal directories, directory symlinks, mount points,
and bind mounts. It skips regular files, dangling symlinks, and hidden names.
It does not filter by filesystem device, creation time, or directory name.

Running `navio` without piped input is an error. Recursive file finding and
the former `ft`/`dt` configuration are no longer supported.

## Shell Setup

The project root defaults to `$HOME/proj`. Override it on any machine before
sourcing the integration:

```sh
export NAVIO_PROJECT_ROOT=/path/to/projects
```

### Zsh (macOS)

Add this to `~/.zshrc`:

```zsh
source /path/to/navio/scripts/navio.zsh
```

### Bash 4+

Add this to `~/.bashrc`:

```bash
source /path/to/navio/scripts/navio.bash
```

Bash 4 or newer is required for editable Readline history. Rocky Linux 9's
Bash satisfies this requirement; macOS should use the Zsh integration because
the system Bash is 3.2.

Both integrations provide:

- `Ctrl-R`: select history and place it on the current editable prompt without
  executing it
- `pj`: alias for `navio_project`
- `nh`: alias for `navio_history`

In Zsh, running `nh` queues the selected history entry on the next prompt. In
Bash, use `Ctrl-R` for editable insertion; running `nh` prints the selected
entry because an already executed Bash command cannot modify the next Readline
buffer safely.

## Keys

| Key | Action |
|---|---|
| Printable ASCII | Extend query |
| `Enter` | Select |
| `Ctrl-C` / `Esc` | Cancel |
| `Ctrl-P` / `Up` | Previous match |
| `Ctrl-N` / `Down` | Next match |
| `Ctrl-U` | Clear query |
| `Ctrl-W` | Delete word backward |
| `Backspace` | Delete character |

The selected candidate is written to stdout. The interactive display is
written to the terminal as a 10-line inline window below the cursor, not a
full-screen view; it is cleared on exit, leaving the prompt and scrollback in
place. The interface is monochrome: a plain search field,
reverse-video selection, and bold matched characters. There are no prompt
arrows, selection markers, or result counts. Empty lists show `No items`;
searches without results show `No matches`.

Long queries scroll horizontally to keep the cursor visible. Long candidates
show their tail with a single truncation ellipsis. The layout adapts to small
terminals and keeps the selection visible on resize. Candidate bytes outside
printable ASCII render as spaces instead of placeholder symbols, preventing
terminal control sequences from executing. Selection returns the original
candidate text; matching and input remain ASCII-oriented.

## License

Navio is released under the [MIT License](LICENSE).
