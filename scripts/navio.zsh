#!/usr/bin/env zsh

# Source this file from ~/.zshrc.

navio_project() {
    local root="${NAVIO_PROJECT_ROOT:-$HOME/proj}"
    local selected

    if [[ ! -d "$root" ]]; then
        print -u2 -r -- "navio: project root is not a directory: $root"
        return 2
    fi

    selected="$(command navio -dir "$root")" || return $?
    [[ -n "$selected" ]] || return 1
    builtin cd -- "$root/$selected"
}

navio_history() {
    local selected

    selected="$(builtin fc -lnr 1 | command navio)" || return $?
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
    zle -N navio_history
    bindkey '^R' navio_history
fi
