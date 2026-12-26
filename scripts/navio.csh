# Source this file from ~/.tcshrc or ~/.cshrc (Rocky Linux 9 tcsh/csh).
# tcsh lacks a Readline/ZLE edit buffer API and Linux disables TIOCSTI,
# so `nh` prints the selected command without executing it.

alias pj 'set _navio_r = $HOME:q/proj; if ($?NAVIO_PROJECT_ROOT) eval '\''if ("$NAVIO_PROJECT_ROOT" != "") set _navio_r = "$NAVIO_PROJECT_ROOT"'\''; set _navio_d = "`navio -dir '\''$_navio_r'\''`"; if ($_navio_d:q != "") cd -- $_navio_r:q/$_navio_d:q; unset _navio_r _navio_d'

# Direct $histfile reading avoids both `history -h -r` (~72 ms at 100k) and
# `history -S` (~80-294 ms full rewrite, which also truncates ~/.history if
# history was not loaded). Set NAVIO_HIST_PIPE=1 for in-memory session history.
alias nh 'set _navio_hf = $HOME:q/.history; if ($?histfile) eval '\''if ("$histfile" != "") set _navio_hf = "$histfile"'\''; set _navio_p = ""; if ($?NAVIO_HIST_PIPE) eval '\''set _navio_p = "$NAVIO_HIST_PIPE"'\''; if ($_navio_p:q == "" && -f $_navio_hf:q && -r $_navio_hf:q) navio -hist $_navio_hf:q; if ($_navio_p:q != "" || ! -f $_navio_hf:q || ! -r $_navio_hf:q) eval '\''history -h -r | navio -hist'\''; unset _navio_hf _navio_p'
