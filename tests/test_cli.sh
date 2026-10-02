#!/bin/sh
set -eu

navio_bin=${1:?usage: test_cli.sh /path/to/navio}

tmp_root=$(mktemp /tmp/navio_cli_root_file.XXXXXX)
tmp_err=$(mktemp /tmp/navio_cli_err.XXXXXX)

cleanup() {
  rm -f "$tmp_root" "$tmp_err"
}
trap cleanup EXIT INT TERM

set +e
"$navio_bin" -dir "$tmp_root" </dev/null > /dev/null 2>"$tmp_err"
rc=$?
set -e

if [ "$rc" -ne 2 ]; then
  echo "FAIL: invalid regular-file root exited $rc, expected 2" >&2
  exit 1
fi

if ! grep -q "is not a directory" "$tmp_err"; then
  echo "FAIL: invalid regular-file root did not report not-a-directory" >&2
  cat "$tmp_err" >&2
  exit 1
fi

echo "  PASS: invalid regular-file root exits 2"
