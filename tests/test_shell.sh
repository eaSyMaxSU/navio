#!/bin/sh
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
bash_script=$repo_dir/scripts/navio.bash
zsh_script=$repo_dir/scripts/navio.zsh

bash -n "$bash_script"
zsh -n "$zsh_script"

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
mkdir -p "$stub_dir" "$project_root/widget"
project_root=$(CDPATH= cd -- "$project_root" && pwd)

printf '%s\n' \
  '#!/bin/sh' \
  '[ "$1" = "-dir" ] || exit 10' \
  '[ "$2" = "$NAVIO_TEST_PROJECT_ROOT" ] || exit 11' \
  'printf "%s\n" widget' >"$stub_dir/navio"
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
printf '%s\n' \
  '#!/bin/sh' \
  'grep -F UNIQUE_NAVIO_HIST_CMD' >"$hist_stub/navio"
chmod +x "$hist_stub/navio"

hist_result=$(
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
if [ "$hist_result" != "UNIQUE_NAVIO_HIST_CMD --flag" ]; then
  echo "FAIL: Bash navio_history left padding on the prompt: '$hist_result'" >&2
  exit 1
fi

echo "  PASS: Bash and Zsh shell integrations"
