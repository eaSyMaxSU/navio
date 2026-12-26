#!/bin/sh
# Install only the pinned compiler and its matching std-store in the build tree.
set -eu
case $(uname -s)-$(uname -m) in
  Linux-x86_64)
    platform=linux-x86_64
    sha=22bc7b4896607dfc0d69dab91db54416b94367b81646e77d12054f682866ec9a ;;
  *) echo 'Blood builds require Linux x86_64' >&2; exit 1 ;;
esac
dest=${1:?expected toolchain directory}
mkdir -p "$dest"
archive=$(mktemp "$dest/archive.XXXXXX")
trap 'rm -f "$archive"' EXIT
curl -fLsS --retry 3 -o "$archive" \
  "https://github.com/anomalyco/blood/releases/download/v0.0.23/blood-0.0.23-$platform.tar.gz"
if command -v sha256sum >/dev/null 2>&1; then
  echo "$sha  $archive" | sha256sum -c -
else
  echo "$sha  $archive" | shasum -a 256 -c -
fi
tar -xzf "$archive" -C "$dest" std-store blood
touch "$dest/blood"
