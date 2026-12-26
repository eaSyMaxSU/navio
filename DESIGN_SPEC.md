# Navio Design Specification

## 1. Scope

Navio is a minimal, high-throughput terminal fuzzy selector written in Blood
0.0.23 for stock Rocky Linux 9 x86_64 servers. It supports exactly two
workflows:

1. Select a command from shell history (Bash, Zsh, or csh/tcsh).
2. Select an immediate child directory under a configured project root.

The release artifact is a single static musl x86_64 ELF binary compiled for
`x86-64-v2` (Nehalem baseline, no AVX2).

### Goals

- Sub-millisecond interactive fuzzy filtering on 50k–100k shell histories with
  low peak RSS.
- Minimal end-to-end `Ctrl-R` / `nh` latency via direct history-file ingestion
  and deduplication.
- Fast, NFS/autofs-safe one-level directory scanning including directory
  symlinks, mount points, and bind mounts.
- Zero runtime dependencies beyond a Linux POSIX terminal.
- Selected history is never automatically executed.

### Non-goals

- Recursive file search or generic file-finder configuration.
- macOS or non-Linux platform support.
- Plugins, previews, networking, or full-screen alternate-screen UI.
- UTF-8-aware fuzzy matching (matching and input are byte-oriented ASCII).

## 2. Public Interface

```text
Usage: navio -dir <path>
       navio -hist [file]
       command | navio
```

- `navio -dir <path>` loads immediate child directories.
- `navio -hist <file>` reads a Bash, Zsh, or csh/tcsh history file directly,
  strips format metadata and leading whitespace, reverses to newest-first
  order, and deduplicates keeping the most recent occurrence.
- `navio -hist` (with piped stdin) strips leading whitespace and deduplicates
  reversed piped history.
- `command | navio` reads plain piped candidates without trimming or
  deduplication.

Exit codes:

| Code | Meaning |
|---|---|
| 0 | A candidate was selected |
| 1 | Selection was cancelled |
| 2 | Usage, input, history, directory, or terminal error |

## 3. Execution Model

Candidate ingestion completes before entering raw mode, producing an immutable
`Items` pool shared lock-free (`std.sync.Shared`) between UI and scoring:

- **Storage layout**: Flat contiguous byte buffer (`data`, padded with 16 zero
  bytes for safe unaligned SIMD loads) plus packed `u64` spans
  `(offset << 16) | len` (`len <= 4095` for scoring). A sparse map stores the
  full lengths of longer history entries for deduplication and selection.
- **Plain stdin ingestion**: Reads into a pre-sized buffer with a zero-copy
  clean-LF fast path; falls back to compaction on CR, empty lines, or lines
  exceeding 4095 bytes (reporting truncation on stderr).
- **History ingestion (`-hist`)**: Reads the file with `fstat` + pre-sized
  `read` (no `mmap`, avoiding `SIGBUS` on concurrent writes/truncation),
  groups timestamped Bash commands by `#<epoch>`, decodes Zsh `: <epoch>:<dur>;`
  headers, continuations and Meta escapes, and skips tcsh `#+<epoch>` timestamps.
  Bash and Zsh pass `NAVIO_HIST_FORMAT` to disambiguate unmarked files. Both
  file and pipe modes trim leading spaces/tabs and deduplicate via an open-addressed
  wyhash table with exact byte verification, released before entering the UI.
- **Directory ingestion (`-dir`)**: Streams entries with a 128 KiB `DirCursor`
  (`getdents64`), accepting `DT_DIR` directly and resolving `DT_LNK` /
  `DT_UNKNOWN` via `statx(..., AT_STATX_DONT_SYNC | AT_NO_AUTOMOUNT, STATX_TYPE)`
  with `fstatat` fallback. When `>= 256` entries require statting, ephemeral
  worker threads (up to `min(4, nproc)`) resolve them in parallel and join
  strictly before signal setup and UI startup.

### Scoring Concurrency

- **Small pools (`total < 12,000`)**: Scored synchronously on the main thread
  (covers virtually all `-dir` roots with zero thread spawn or wake-fd
  overhead).
- **Large pools (`total >= 12,000`)**: Signal masks (`SIGTERM`, `SIGQUIT`,
  `SIGHUP`, `SIGINT`) are opened and the first frame is painted *before*
  spawning the persistent scorer worker and up to `min(8, nproc)` helper
  threads, guaranteeing clean `signalfd` delivery and minimal time-to-first-frame.

## 4. Core Components

| Module | Responsibility |
|---|---|
| `main.blood` | CLI parsing (`-dir`, `-hist`, pipe, `-h`), top-level error/signal exit |
| `candidates.blood` | `Items` pool, plain stdin, `-hist` parser/dedup, `-dir` `statx` scanner |
| `fuzzy.blood` | `@overflow(wrap)` `std.simd.u8x16` sparse-column DP, `u32` bitmasks, highlight positions |
| `scorer.blood` | Sync & multi-threaded sharded scoring, lazy `u32` masks, top-256 heap, 12-level bitset prefix stack |
| `render.blood` | Zero-alloc reusable ANSI frame builder and ASCII sanitization |
| `terminal.blood` | `TermExitBridge` raw mode, `signalfd`, input coalescing, inline 10-line event loop |

## 5. Fuzzy Matching & Scoring

Matching is case-insensitive ASCII ordered-subsequence matching with bonuses
for word boundaries, consecutive matches, exact case, camelCase, and leading
characters, minus gap penalties.

- **SIMD matcher (`fuzzy.blood`)**: Uses `std.simd.u8x16` 16-byte scans with
  branchless `(b | 0x20)` alpha matching and closed-form gap decay across
  skipped non-matching columns.
- **Prefiltering & caching (`scorer.blood`)**:
  - Compact 32-bit ASCII character presence masks (`400 KiB` per 100k items)
    built lazily in parallel while idle after initial render.
  - 12-level shard-local bitset prefix stack for incremental narrowing on
    typing and O(1) cache restore on Backspace.
  - Online fixed-256 min-heap (`TopHeap`) instead of full sorting or tail
    materialization.
  - O(1) empty-query short-circuit (`Ctrl-U`) without worker round-trip.
  - Relaxed atomic query-generation counter to abort stale work immediately.

## 6. Terminal Safety

- Raw mode is restored on normal exit and handled signals via `TermExitBridge`
  and `signalfd`.
- UI output goes to stderr; the selected item alone goes to stdout.
- Inline 10-line monochrome window (plain search field, reverse-video
  selection, bold matched characters) with a 3 ms result-coalescing grace
  window to prevent blank-row flicker during fast scoring.
- Candidate bytes outside printable ASCII `0x20..0x7e` render as spaces;
  selection outputs the exact original candidate bytes.
- Exit emits `\033[J`, `\0338`, and `\033[?25h` and restores `termios`.

## 7. Shell Integrations

- **Project navigation (`pj` / `navio_project`)**: Reads
  `${NAVIO_PROJECT_ROOT:-$HOME/proj}`, invokes `navio -dir "$root"`, and
  changes directory safely (`CDPATH= builtin cd -- "${root%/}/$selected"` in
  Bash/Zsh; `:q`-quoted `cd --` in `tcsh`).
- **Bash 4+ (`scripts/navio.bash`)**: Binds `Ctrl-R` via `bind -x`. When
  `$HISTFILE` is readable and writable and `NAVIO_HIST_PIPE` is unset, flushes
  new commands via `builtin history -a` and invokes `navio -hist "$HISTFILE"`.
  Otherwise, or if the flush fails, uses `builtin fc -lnr 1 | command navio -hist`.
  Assigns selection to `READLINE_LINE` without executing.
- **Zsh (`scripts/navio.zsh`)**: Registers `navio_history` as a ZLE widget
  bound to `Ctrl-R` and enables `inc_append_history` in interactive shells
  (unless `share_history` or `inc_append_history_time` is already set) so
  `$HISTFILE` stays current without `fc -AI` rewrite overhead. Uses `fc` for
  missing, unreadable or read-only files. Assigns to
  `BUFFER` or queues with `print -z` via `nh`.
- **csh / tcsh (`scripts/navio.csh`)**: Provides `pj` and `nh` aliases. `nh`
  reads `$histfile` (default `~/.history`) directly with `navio -hist`
  (avoiding `history -S` full-file rewrites and truncation) or falls back to
  `history -h -r | navio -hist`, printing the selection cleanly without
  `TIOCSTI`.

## 8. Build & Verification

- **Build**: `make linux-x86_64` compiles with
  `BLOOD_CPU=x86-64-v2 --opt 3 --lto full --target x86_64-unknown-linux-musl`
  and strips the resulting static binary.
- **Checks**:
  - `make test-blood`: `blood check`, `blood test`, subsequence fuzzing,
    `tests/test_cli.sh`, `tests/test_shell.sh`, and `tests/pty_navio.py`.
  - `make test-blood-tsan`: ThreadSanitizer PTY verification.
  - `make test-linux-compat`: Verifies zero `INTERP`/`NEEDED` with `readelf`,
    runs `tests/rocky-smoke` in stock `rockylinux:9` Docker (`UID 1000`,
    `--network none`), and boots the stock Rocky 9 kernel in QEMU `-cpu Nehalem`
    (asserting no AVX2) to verify end-to-end compatibility.
