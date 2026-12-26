#!/usr/bin/env zsh

# Source this file from ~/.zshrc.

navio_project() {
    local root="${NAVIO_PROJECT_ROOT:-$HOME/proj}"
    local selected

    selected="$(command navio -dir "$root")" || return $?
    [[ -n "$selected" ]] || return 1
    CDPATH= builtin cd -- "${root%/}/$selected"
}

navio_history() {
    local selected

    if [[ -z "${NAVIO_HIST_PIPE:-}" && -n "${HISTFILE:-}" && -f "$HISTFILE" && -r "$HISTFILE" && -w "$HISTFILE" ]]; then
        # Without EXTENDED_HISTORY the file has no Zsh format marker.
        selected="$(NAVIO_HIST_FORMAT=zsh command navio -hist "$HISTFILE")" || return $?
    else
        selected="$(builtin fc -lnr 1 | command navio -hist)" || return $?
    fi
    [[ -n "$selected" ]] || return 1

    if [[ -n ${WIDGET:-} ]]; then
        BUFFER="$selected"
        CURSOR=${#BUFFER}
        zle reset-prompt
    else
        print -z -- "$selected"
    fi
}

alias nh=navio_history
alias pj=navio_project

if [[ -o interactive ]]; then
    # Keep $HISTFILE current per command (O(1) append) without fc -AI's ~38 ms O(N) rewrite.
    [[ -o share_history || -o inc_append_history_time ]] || setopt inc_append_history
    zle -N navio_history
    bindkey '^R' navio_history
fi
