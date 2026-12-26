#!/usr/bin/env bash

# Source this file from ~/.bashrc. Bash 4+ is required for READLINE_LINE.

navio_project() {
    local root="${NAVIO_PROJECT_ROOT:-$HOME/proj}"
    local selected

    selected="$(command navio -dir "$root")" || return $?
    [[ -n "$selected" ]] || return 1
    CDPATH= builtin cd -- "${root%/}/$selected"
}

navio_history() {
    local selected

    if [[ -z "${NAVIO_HIST_PIPE:-}" && -n "${HISTFILE:-}" && -f "$HISTFILE" && -r "$HISTFILE" && -w "$HISTFILE" ]] &&
       builtin history -a 2>/dev/null; then
        # Bash only uses timestamps as multiline delimiters with HISTTIMEFORMAT set.
        selected="$(NAVIO_HIST_FORMAT=bash${HISTTIMEFORMAT+-timed} command navio -hist "$HISTFILE")" || return $?
    else
        selected="$(builtin fc -lnr 1 | command navio -hist)" || return $?
    fi
    [[ -n "$selected" ]] || return 1

    if [[ ${NAVIO_READLINE_WIDGET:-0} == 1 ]]; then
        READLINE_LINE="$selected"
        READLINE_POINT=${#READLINE_LINE}
    else
        printf '%s\n' "$selected"
    fi
}

alias nh=navio_history
alias pj=navio_project

if [[ $- == *i* ]]; then
    if ((BASH_VERSINFO[0] >= 4)); then
        bind -x '"\C-r":NAVIO_READLINE_WIDGET=1 navio_history'
    else
        printf 'navio: Ctrl-R history requires Bash 4 or newer\n' >&2
    fi
fi
