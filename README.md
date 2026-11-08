# Navio

Navio is a small terminal fuzzy selector for two shell workflows:

- editable Bash/Zsh history search
- one-level project directory selection

It is written in C and produces native macOS arm64 and static Linux x86_64
binaries.

## Build

```sh
make                    # Native macOS arm64 binary
make test               # Unit, CLI, Bash, and Zsh tests
make test-tsan          # ThreadSanitizer tests
make fuzz               # Build the fuzzy-matcher fuzz target
make test-valgrind      # Native Linux Valgrind checks via Docker
make linux-x86_64       # Static Linux x86_64 binary via Docker
make test-linux-compat  # Smoke test on Rocky Linux 9 via Docker
make release            # Both release binaries plus SHA256SUMS
make clean
```

Native builds require a C11 compiler and POSIX threads. The tests also use
Bash and Zsh. Container targets require Docker with a running engine: start
Docker Desktop on macOS, or Docker Engine on Linux. Run `make check-docker`
to check the connection. Override the client with `DOCKER=/path/to/docker`.

Linux release builds explicitly use `linux/amd64`; Docker Desktop provides
emulation on Apple silicon. Valgrind runs in a native-architecture Linux
container. The resulting binaries run directly on their target machines.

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
