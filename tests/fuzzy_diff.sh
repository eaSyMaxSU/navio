#!/bin/sh
# Run with sh tests/fuzzy_diff.sh [seed]. Keep test-only FFI out of navio.
set -eu
cd "$(dirname "$0")/.."
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cp fuzzy.blood "$dir/"
cat > "$dir/package.blood" <<'EOF'
Package { name: "navio", ffi: Ffi { symbols: ["blood_match"] } }
EOF
cat > "$dir/export.blood" <<'EOF'
namespace navio
@export("blood_match")
pub fn blood_match(q: [u8], c: [u8], mut out: [u64]) -> i32 {
    let pattern = prepare(q)
    let s = score(mut pattern, c)
    let hits = positions(q, c)
    out[0] = hits.len()
    for i in 0..hits.len() { out[i + 1] = hits[i] }
    s
}
EOF
(cd "$dir" && blood build navio --emit cdylib --emit-header matcher.h -o libmatcher.so)
cc -std=c11 -O2 -Wall -Wextra -Isrc -I"$dir" tests/fuzzy_diff.c src/fuzzy.c \
    -L"$dir" -lmatcher -Wl,-rpath,"$dir" -o "$dir/diff"
"$dir/diff" "${1:-42}"
