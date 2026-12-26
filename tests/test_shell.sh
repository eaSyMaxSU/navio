#!/bin/sh
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
bash_script=$repo_dir/scripts/navio.bash
zsh_script=$repo_dir/scripts/navio.zsh
csh_script=$repo_dir/scripts/navio.csh

bash -n "$bash_script"
zsh -n "$zsh_script"
if command -v tcsh >/dev/null 2>&1; then
  tcsh -n "$csh_script"
fi

bash --noprofile --norc -c '
  source "$1"
  declare -F navio_history >/dev/null
  declare -F navio_project >/dev/null
  alias nh >/dev/null
  alias pj >/dev/null
' navio-test "$bash_script"

zsh -f -c '
  source "$1"
  (( $+functions[navio_history] ))
  (( $+functions[navio_project] ))
  alias nh >/dev/null
  alias pj >/dev/null
' navio-test "$zsh_script"

tmp_dir=$(mktemp -d "${TMPDIR:-/tmp}/navio-shell.XXXXXX")
cleanup() {
  rm -rf "$tmp_dir"
}
trap cleanup EXIT INT TERM

stub_dir=$tmp_dir/bin
project_root=$tmp_dir/project\ root
decoy_dir=$tmp_dir/decoy
mkdir -p "$stub_dir" "$project_root/widget" "$decoy_dir/relproj/widget" "$tmp_dir/work/relproj/widget"
project_root=$(CDPATH= cd -- "$project_root" && pwd)

printf '%s\n' \
  '#!/bin/sh' \
  '[ "$1" = "-dir" ] || exit 10' \
  '[ "$2" = "$NAVIO_TEST_PROJECT_ROOT" ] || exit 11' \
  'printf "%s\n" "${NAVIO_STUB_OUT-widget}"' >"$stub_dir/navio"
chmod +x "$stub_dir/navio"

expected=$project_root/widget

bash_result=$(
  PATH="$stub_dir:$PATH" \
  NAVIO_PROJECT_ROOT="$project_root" \
  NAVIO_TEST_PROJECT_ROOT="$project_root" \
  bash --noprofile --norc -c 'source "$1"; navio_project; pwd' \
    navio-test "$bash_script"
)
[ "$bash_result" = "$expected" ]

zsh_result=$(
  PATH="$stub_dir:$PATH" \
  NAVIO_PROJECT_ROOT="$project_root" \
  NAVIO_TEST_PROJECT_ROOT="$project_root" \
  zsh -f -c 'source "$1"; navio_project; pwd' \
    navio-test "$zsh_script"
)
[ "$zsh_result" = "$expected" ]

# Verify CDPATH cannot hijack relative NAVIO_PROJECT_ROOT.
expected_rel=$(CDPATH= cd -- "$tmp_dir/work/relproj/widget" && pwd)
bash_cdpath=$(
  cd "$tmp_dir/work"
  PATH="$stub_dir:$PATH" \
  CDPATH="$decoy_dir" \
  NAVIO_PROJECT_ROOT="relproj" \
  NAVIO_TEST_PROJECT_ROOT="relproj" \
  bash --noprofile --norc -c 'source "$1"; navio_project; pwd' \
    navio-test "$bash_script"
)
[ "$bash_cdpath" = "$expected_rel" ]

zsh_cdpath=$(
  cd "$tmp_dir/work"
  PATH="$stub_dir:$PATH" \
  CDPATH="$decoy_dir" \
  NAVIO_PROJECT_ROOT="relproj" \
  NAVIO_TEST_PROJECT_ROOT="relproj" \
  zsh -f -c 'source "$1"; navio_project; pwd' \
    navio-test "$zsh_script"
)
[ "$zsh_cdpath" = "$expected_rel" ]

zsh_binding=$(zsh -f -ic 'source "$1"; bindkey "^R"' \
  navio-test "$zsh_script" 2>/dev/null)
case $zsh_binding in
  *navio_history*) ;;
  *)
    echo "FAIL: Zsh Ctrl-R is not bound to navio_history" >&2
    exit 1
    ;;
esac

if bash --noprofile --norc -c '(( BASH_VERSINFO[0] >= 4 ))'; then
  bash_binding=$(bash --noprofile --norc -ic \
    'source "$1"; bind -X' navio-test "$bash_script" 2>/dev/null)
  case $bash_binding in
    *navio_history*) ;;
    *)
      echo "FAIL: Bash Ctrl-R is not bound to navio_history" >&2
      exit 1
      ;;
  esac
fi

hist_stub=$tmp_dir/histbin
mkdir -p "$hist_stub"
cat >"$hist_stub/navio" <<'STUB'
#!/bin/sh
[ "$1" = "-hist" ] || exit 20
if [ "$#" -eq 2 ]; then
  printf 'FILE:%s\n' "$2"
elif [ "$#" -eq 1 ]; then
  line=$(grep -F UNIQUE_NAVIO_HIST_CMD | head -n 1)
  printf 'PIPE:%s\n' "${line#"${line%%[![:space:]]*}"}"
else
  exit 21
fi
STUB
chmod +x "$hist_stub/navio"

# 1. Bash pipe fallback when HISTFILE is empty (no sed; navio -hist receives stdin).
hist_pipe=$(
  PATH="$hist_stub:$PATH" \
  bash --noprofile --norc -c '
    source "$1"
    HISTFILE=
    HISTSIZE=100
    set -o history
    history -c
    history -s "UNIQUE_NAVIO_HIST_CMD --flag"
    navio_history
  ' navio-test "$bash_script"
)
[ "$hist_pipe" = "PIPE:UNIQUE_NAVIO_HIST_CMD --flag" ]

# 2. Bash direct HISTFILE fast path + O(1) history -a flush.
bash_hf=$tmp_dir/bash_history
printf '%s\n' "old_cmd" >"$bash_hf"
hist_file=$(
  PATH="$hist_stub:$PATH" \
  bash --noprofile --norc -c '
    source "$1"
    HISTFILE="$2"
    HISTSIZE=100
    set -o history
    history -r
    history -s "UNIQUE_FLUSHED_CMD"
    navio_history
  ' navio-test "$bash_script" "$bash_hf"
)
[ "$hist_file" = "FILE:$bash_hf" ]
grep -Fq "UNIQUE_FLUSHED_CMD" "$bash_hf"

# 3. Bash NAVIO_HIST_PIPE=1 forces pipe mode even when HISTFILE is readable.
hist_forced=$(
  PATH="$hist_stub:$PATH" \
  NAVIO_HIST_PIPE=1 \
  bash --noprofile --norc -c '
    source "$1"
    HISTFILE="$2"
    HISTSIZE=100
    set -o history
    history -c
    history -s "UNIQUE_NAVIO_HIST_CMD --pipe"
    navio_history
  ' navio-test "$bash_script" "$bash_hf"
)
[ "$hist_forced" = "PIPE:UNIQUE_NAVIO_HIST_CMD --pipe" ]

# 4. Zsh direct HISTFILE fast path and NAVIO_HIST_PIPE=1 fallback.
zsh_hf=$tmp_dir/zsh_history
printf '%s\n' ": 1700000000:0;ZSH_FILE_CMD" >"$zsh_hf"
zsh_file=$(
  PATH="$hist_stub:$PATH" \
  zsh -f -c '
    source "$1"
    HISTFILE="$2"
    WIDGET=navio_history
    zle() { :; }
    navio_history
    printf "%s\n" "$BUFFER"
  ' navio-test "$zsh_script" "$zsh_hf"
)
[ "$zsh_file" = "FILE:$zsh_hf" ]

zsh_forced=$(
  PATH="$hist_stub:$PATH" \
  NAVIO_HIST_PIPE=1 \
  zsh -f -c '
    source "$1"
    HISTFILE="$2"
    HISTSIZE=100
    print -s "UNIQUE_NAVIO_HIST_CMD --zsh-pipe"
    WIDGET=navio_history
    zle() { :; }
    navio_history
    printf "%s\n" "$BUFFER"
  ' navio-test "$zsh_script" "$zsh_hf"
)
[ "$zsh_forced" = "PIPE:UNIQUE_NAVIO_HIST_CMD --zsh-pipe" ]

# 5. Optional tcsh/csh verification when tcsh is available.
if command -v tcsh >/dev/null 2>&1; then
  mkdir -p "$project_root/-weird *name"
  csh_pj=$(
    PATH="$stub_dir:$PATH" \
    HOME="$tmp_dir" \
    NAVIO_PROJECT_ROOT="$project_root" \
    NAVIO_TEST_PROJECT_ROOT="$project_root" \
    NAVIO_STUB_OUT="-weird *name" \
    tcsh -f <<CSHEOF
source "$csh_script"
pj
pwd
CSHEOF
  )
  [ "$csh_pj" = "$project_root/-weird *name" ]

  csh_cancel=$(
    PATH="$stub_dir:$PATH" \
    HOME="$tmp_dir" \
    NAVIO_PROJECT_ROOT="$project_root" \
    NAVIO_TEST_PROJECT_ROOT="$project_root" \
    NAVIO_STUB_OUT="" \
    tcsh -f <<CSHEOF
cd /tmp
source "$csh_script"
pj
pwd
CSHEOF
  )
  [ "$csh_cancel" = "/tmp" ]

  printf '%s\n' "TCSH_FILE_CMD" >"$tmp_dir/.history"
  csh_nh_file=$(
    PATH="$hist_stub:$PATH" \
    HOME="$tmp_dir" \
    tcsh -f <<CSHEOF
source "$csh_script"
nh
CSHEOF
  )
  [ "$csh_nh_file" = "FILE:$tmp_dir/.history" ]
  # Verify nh did not truncate ~/.history.
  [ "$(wc -l < "$tmp_dir/.history")" -eq 1 ]

  csh_space_hf="$tmp_dir/my hist"
  printf '%s\n' "TCSH_CUSTOM_CMD" >"$csh_space_hf"
  csh_nh_custom=$(
    PATH="$hist_stub:$PATH" \
    HOME="$tmp_dir" \
    tcsh -f <<CSHEOF
source "$csh_script"
set histfile = "$csh_space_hf"
nh
CSHEOF
  )
  [ "$csh_nh_custom" = "FILE:$csh_space_hf" ]

  csh_seed="$tmp_dir/csh_seed"
  printf '%s\n' "UNIQUE_NAVIO_HIST_CMD --tcsh" >"$csh_seed"
  rm -f "$tmp_dir/.history"
  csh_nh_pipe=$(
    PATH="$hist_stub:$PATH" \
    HOME="$tmp_dir" \
    tcsh -f <<CSHEOF
source "$csh_script"
set history = 100
history -L "$csh_seed"
nh
CSHEOF
  )
  case $csh_nh_pipe in
    PIPE:*UNIQUE_NAVIO_HIST_CMD*) ;;
    *)
      echo "FAIL: tcsh nh pipe fallback returned: '$csh_nh_pipe'" >&2
      exit 1
      ;;
  esac
fi

echo "  PASS: Bash, Zsh, and csh/tcsh shell integrations"
