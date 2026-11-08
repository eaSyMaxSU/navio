# Navio Design Specification

## 1. Scope

Navio is a terminal fuzzy selector optimized for two operations:

1. Select a command from shell history and return it to the editable prompt.
2. Select an immediate child directory under a configured project root.

Supported platforms are macOS arm64 and Rocky Linux 9 x86_64. The Linux
artifact is a static musl binary built with Docker.

### Goals

- Fast fuzzy filtering for large histories.
- Correct handling of project directories, directory symlinks, mount points,
  and bind mounts.
- No runtime dependencies beyond a POSIX terminal and pthreads.
- Selected history is editable and is never automatically executed.
- Small, direct implementation with no unused generic file-finder features.

### Non-goals

- Recursive file search.
- File suffix or dot-entry configuration.
- csh/tcsh integration.
- Plugins, previews, networking, or GUI behavior.
- UTF-8-aware matching. Input and matching are byte-oriented ASCII.

## 2. Public Interface

```text
Usage: navio -dir <path>
       command | navio
```

`navio -dir <path>` loads immediate child directories. With no arguments,
stdin must be a pipe containing one candidate per line. A TTY on stdin with no
`-dir` argument is a usage error.

Exit codes:

| Code | Meaning |
|---|---|
| 0 | A candidate was selected |
| 1 | Selection was cancelled |
| 2 | Usage, input, directory, terminal, or allocation error |

## 3. Execution Model

Candidate ingestion finishes before the interactive UI starts:

```text
pipe or one-level directory scan
             |
             v
      immutable candidates
             |
             v
 main input/render thread <----> asynchronous scorer thread
```

The candidate pool is immutable while scoring. This removes the need for a
scanner thread, candidate mutex, scan-progress state, and concurrent-ingestion
logic. One scorer thread remains because a large shell history can take longer
than one input frame to rank; query versions prevent stale results from being
published after rapid typing.

### Pipe ingestion

- Read with `getline()` in batches.
- Strip trailing CR/LF and ignore empty lines.
- Cap individual candidates at 4095 bytes and report truncation.
- Reopen stdin from `/dev/tty` after the input pipe reaches EOF.

### Directory ingestion

- Validate the root with `stat()`, `S_ISDIR()`, and `opendir()` before raw mode.
- Inspect one directory level with `readdir()` and `fstatat()`.
- Include normal directories and symlinks whose targets are directories.
- Include mount points and bind mounts without comparing `st_dev`.
- Skip hidden names, regular files, non-directory symlinks, and dangling
  symlinks.
- Return candidate names relative to the selected root.
- Do not use creation time or any name-specific inclusion rule.

## 4. Core Components

| Component | Responsibility |
|---|---|
| `arena.c` | Bulk lifetime storage for candidate strings |
| `args.c` | Parse pipe mode, `-dir`, and help |
| `fs_scanner.c` | Load immediate project directories |
| `fuzzy.c` | Score candidates and calculate highlight positions |
| `scorer.c` | Rank immutable candidates asynchronously |
| `input.c` | Parse terminal key sequences |
| `render.c` / `render_buf.c` | Build and emit bounded ANSI frames |
| `state.c` | Own candidates, query, matches, and scorer synchronization |
| `terminal.c` | Raw mode, inline window, resize, and restoration |
| `main.c` | Ingestion, event loop, selection, and cleanup |

Candidate storage uses fixed-size pointer chunks backed by a string arena.
Chunks avoid moving existing candidates and allow large histories without a
single large reallocation.

## 5. Fuzzy Matching

Matching is case-insensitive ordered-subsequence matching with ranking bonuses
for boundaries, consecutive characters, exact case, camel case, and the first
character. Gap penalties lower weak scattered matches.

The scorer:

- filters the previous result set when one character is appended;
- checks query versions during long runs and abandons stale work;
- partially selects and sorts only the best 4096 entries for large result
  sets;
- preserves candidate order when scores are equal.

`nav` matches `navio` because all query characters occur in order. `navx`
does not match it.

## 6. Terminal Safety

- Raw mode is restored on normal exit and handled signals.
- The UI is written to stderr; the selected value alone is written to stdout.
- The monochrome UI uses a marker-free search field, reverse-video selection,
  and bold matches, with no result-count footer.
- Empty states use plain text. Long queries scroll horizontally, candidates
  retain their tail with an ellipsis, and resize keeps the selection visible.
- Candidate bytes outside printable ASCII `0x20..0x7e` render as spaces, preventing
  candidate-supplied terminal escape sequences.
- Rendering uses a fixed-capacity output buffer and bounded terminal rows.
- The UI is an inline window, not a full-screen alternate screen: ten lines
  (search field plus nine matches) open directly below the cursor line,
  scrolling the screen if needed. Frames use only relative cursor movement.
  On exit the window is cleared and the cursor returns to its original
  position, leaving the shell prompt and scrollback intact.
- `Ctrl-C` and `Esc` cancel without output.

## 7. Shell Integrations

### Shared project behavior

`navio_project` reads the root from:

```text
${NAVIO_PROJECT_ROOT:-$HOME/proj}
```

It runs `navio -dir "$root"` and changes directory only after a successful,
non-empty selection. `pj` is its short alias.

### Bash 4+

`scripts/navio.bash` binds `Ctrl-R` with `bind -x`. `navio_history` pipes
`fc -lnr 1` into Navio, then assigns the result to `READLINE_LINE` and places
`READLINE_POINT` at the end. The command is not executed.

The `nh` alias remains available. When called as a normal Bash command it
prints the selected entry; Bash cannot safely modify a future Readline buffer
after a command has already been accepted. Editable insertion uses `Ctrl-R`.

### Zsh

`scripts/navio.zsh` registers `navio_history` as a ZLE widget and binds it to
`Ctrl-R`. The selected entry is assigned to `BUFFER`, `CURSOR` moves to the end,
and ZLE redraws the prompt. When called through `nh`, `print -z` queues the
entry for the next prompt.

## 8. Build And Release

The native macOS build uses the host C compiler. Docker provides Linux-only
validation and artifacts:

| Target | Result |
|---|---|
| `make` | `build_macos_arm64/navio` |
| `make linux-x86_64` | `build_linux_x86_64/navio` |
| `make test-valgrind` | Native-architecture Linux tests under Valgrind |
| `make test-linux-compat` | Rocky Linux 9 smoke test |
| `make release` | Both binaries and `release/SHA256SUMS` |

`Dockerfile` builds and strips the static Alpine 3.23/musl binary.
`Dockerfile.valgrind` builds debug tests on Debian and runs every C test
under Valgrind. It also runs the Bash and Zsh integration tests.

On macOS, start Docker Desktop before building; Linux requires Docker Engine.
`make check-docker` checks the client and engine before container targets run.
Linux artifacts explicitly target `linux/amd64`, including on Apple silicon.
The `.dockerignore` allowlist sends only build sources to the engine.
Valgrind checks stop at the first failure.

## 9. Verification

Required checks for a release:

```sh
make test
make test-tsan
make fuzz
./build_fuzz/fuzz_fuzzy -max_total_time=5
make test-valgrind
make test-linux-compat
make release
```

Coverage includes argument errors, invalid roots, one-level scanning,
directory symlinks, mount points, hidden-name policy, query churn, large
equal-score sets, terminal escape sanitization, Bash/Zsh syntax, aliases, key
bindings, configurable roots, and roots containing spaces.
