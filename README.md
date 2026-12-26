# Navio

Navio is a fast, minimal terminal fuzzy selector built in Blood for stock
Rocky Linux 9 x86_64 servers. It focuses strictly on two shell workflows:

- shell history search (Bash, Zsh, and csh/tcsh)
- one-level project directory selection (`navio -dir`)

The Linux binary is a single static musl executable compiled for `x86-64-v2`
(Rocky Linux 9 baseline, no AVX2 required) and needs no extra packages or root
access.

## Install a prebuilt binary

Download `navio_linux_x86_64` and `SHA256SUMS` from a release into an empty
directory, verify the checksum, and install:

```sh
sha256sum --ignore-missing -c SHA256SUMS &&
  install -Dm755 navio_linux_x86_64 "$HOME/.local/bin/navio"
```

Add `export PATH="$HOME/.local/bin:$PATH"` to your shell startup file before
sourcing the shell integration.

## Build and test

The build downloads and verifies Blood 0.0.23 using `curl`, `shasum`, and
`tar`. Building requires a Linux x86_64 host with Clang 19, LLD 19, and
`musl-dev` (on Debian, `export PATH=/usr/lib/llvm-19/bin:$PATH`). Tests use
Python 3, Bash, Zsh, and optionally `tcsh`.

```sh
make linux-x86_64       # build_linux_x86_64/navio (x86-64-v2, static musl, LTO)
make test-blood         # blood check/test/fuzz, CLI, shell, and PTY tests
make test-blood-tsan    # ThreadSanitizer PTY run
make bench-blood        # 50k/100k PTY benchmark
make test-linux-compat  # Verify static binary in stock Rocky 9 Docker + QEMU Nehalem VM
make release            # Package release/navio_linux_x86_64 + SHA256SUMS
```

`make test-linux-compat` runs without installing packages inside the guest
using Docker, `binutils`, `curl`, `bsdtar`, and `qemu-system-x86_64` on a
Rocky 9 kernel and Nehalem (`x86-64-v2`, no AVX2) CPU.

## Command Line

Select an immediate child directory:

```sh
navio -dir "$HOME/proj"
```

Select from deduplicated shell history (file or pipe):

```sh
navio -hist "$HISTFILE"
fc -lnr 1 | navio -hist
```

Select from plain piped lines:

```sh
printf '%s\n' alpha beta gamma | navio
```

Directory mode includes normal directories, directory symlinks, mount points,
and bind mounts while skipping regular files, dangling symlinks, and hidden
names. On Linux it uses `statx(..., AT_STATX_DONT_SYNC | AT_NO_AUTOMOUNT)` to
avoid unnecessary NFS revalidation and autofs triggers.

History mode (`-hist [file]`) reads Bash (`#<epoch>`), Zsh (`: <epoch>:<dur>;`
with `\` continuations), and csh/tcsh (`#+<epoch>`) files directly in
newest-first order, strips leading spaces/tabs, and deduplicates keeping the
most recent occurrence. It restores embedded newlines in timestamped Bash
history and decodes Zsh history escapes. For Zsh files without timestamps,
use the Zsh integration or `NAVIO_HIST_FORMAT=zsh navio -hist "$HISTFILE"`.
With no file argument, `-hist` treats each piped line as a separate command.

History search scores the first 4095 bytes of each command, but deduplication
and selection use the complete command. Plain input without `-hist` truncates
lines longer than 4095 bytes and prints a warning.

## Shell Setup

The project root defaults to `$HOME/proj`. Override it before sourcing:

```sh
export NAVIO_PROJECT_ROOT=/path/to/projects
```

By default, the shell integrations read `$HISTFILE` / `$histfile` directly via
`navio -hist` for lowest latency, falling back to an in-memory pipe when the
history file is unset or unreadable. Bash and Zsh also fall back when the file
is read-only, as does Bash if `history -a` fails. Set `NAVIO_HIST_PIPE=1` to
force the in-memory pipe (useful when `$HOME` is on slow NFS).

### Bash 4+

Add to `~/.bashrc`:

```bash
source /path/to/navio/scripts/navio.bash
```

- `Ctrl-R`: flushes unsaved session lines via `history -a`, selects with
  `navio -hist`, and inserts into `READLINE_LINE` without executing it
- `nh`: alias for `navio_history` (prints the selection)
- `pj`: alias for `navio_project`

### Zsh

Add to `~/.zshrc`:

```zsh
source /path/to/navio/scripts/navio.zsh
```

- Enables `inc_append_history` in interactive shells (unless `share_history`
  or `inc_append_history_time` is already active) so `$HISTFILE` stays current
  without `fc -AI` rewrite latency
- `Ctrl-R`: selects with `navio -hist` and inserts into `BUFFER` without
  executing it
- `nh`: queues the selection onto the next prompt (`print -z`)
- `pj`: alias for `navio_project`

### csh / tcsh

Add to `~/.tcshrc` or `~/.cshrc`:

```csh
source /path/to/navio/scripts/navio.csh
```

- `nh`: reads `$histfile` (default `~/.history`) with `navio -hist` (or pipes
  `history -h -r | navio -hist` when unavailable or `NAVIO_HIST_PIPE=1`) and
  prints the selected command without executing it (`tcsh` has no edit-buffer
  widget API and modern Linux disables `TIOCSTI`)
- `pj`: selects a subdirectory with `navio -dir` and changes into it safely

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

The selected candidate is written to stdout. The UI renders to stderr as a
10-line monochrome inline window below the cursor (search field plus nine
matches) and clears cleanly on exit, leaving prompt and scrollback intact.
Non-printable candidate bytes render as spaces to prevent terminal escape
injection while selection returns the original candidate bytes.

## License

Navio is released under the [MIT License](LICENSE).
