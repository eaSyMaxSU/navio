#!/usr/bin/env bash
# Usage: bash tests/rocky.sh PATH_TO_BINARY (Linux, Docker, binutils, curl,
# bsdtar and qemu-system-x86_64; no KVM or guest package installs needed).
set -euo pipefail
export LC_ALL=C
[[ $# == 1 && -f $1 ]] || { echo "usage: bash $0 PATH_TO_BINARY" >&2; exit 2; }
tests=$(dirname "$(realpath "$0")")
cache=${XDG_CACHE_HOME:-$HOME/.cache}/navio/rocky9
mkdir -p "$cache"
work=$(mktemp -d "$cache/run.XXXXXXXX")
cleanup() {
  if [[ -n ${container:-} ]]; then "${docker[@]}" rm "$container" >/dev/null; fi
  rm -rf "$work"
}
trap cleanup EXIT

# Take one snapshot for inspection, the read-only Docker mount and the initrd.
mkdir -m 755 "$work/suite"
install -m 755 -- "$1" "$work/suite/navio"
install -m 644 "$tests"/rocky-{smoke,bashrc} "$tests/../scripts/navio.bash" "$work/suite/"
install -m 755 "$tests/rocky-init" "$work/init"
elf=$(readelf -Whld "$work/suite/navio")
if ! grep -Eq 'Class: +ELF64$' <<<"$elf" ||
   ! grep -Eq 'Machine: +Advanced Micro Devices X86-64$' <<<"$elf" ||
   ! grep -Eq 'Type: +(EXEC|DYN) ' <<<"$elf" ||
   grep -Eq '^[[:space:]]*INTERP |\(NEEDED\)' <<<"$elf"; then
  echo 'Expected a static x86_64 ELF executable without INTERP or NEEDED' >&2
  exit 1
fi
echo 'PASS: static x86_64 ELF, no INTERP or NEEDED'

docker=(docker)
if ! docker info >/dev/null 2>&1; then docker=(sudo docker); fi
image=rockylinux:9
echo "Docker: $image"
"${docker[@]}" run --rm --platform linux/amd64 --network none --user 1000:1000 \
  -v "$work/suite:/suite:ro" "$image" timeout 45 bash /suite/rocky-smoke

# Cache only the stock OS, never the binary or tests. Publish completed files
# by rename so interrupted runs cannot leave a partially populated cache.
id=$("${docker[@]}" image inspect --format '{{.Id}}' "$image")
rootfs=$cache/${id#sha256:}.cpio
if [[ ! -s $rootfs ]]; then
  container=$("${docker[@]}" create --platform linux/amd64 "$image")
  "${docker[@]}" export "$container" | bsdtar --format newc -cf "$work/rootfs" @-
  mv "$work/rootfs" "$rootfs"
fi
if [[ ! -s $cache/vmlinuz ]]; then
  curl -fsSL --retry 3 -o "$work/kernel" \
    https://dl.rockylinux.org/pub/rocky/9/BaseOS/x86_64/os/images/pxeboot/vmlinuz
  mv "$work/kernel" "$cache/vmlinuz"
fi
bsdtar --format newc -cf "$work/overlay" -C "$work" init suite
cat "$rootfs" "$work/overlay" >"$work/boot.cpio"
echo 'VM: Rocky 9, Nehalem (TCG)'
timeout 120 qemu-system-x86_64 -nodefaults -no-reboot -display none -serial stdio \
  -nic none -m 1024 -smp 2 -cpu Nehalem -accel tcg -kernel "$cache/vmlinuz" \
  -initrd "$work/boot.cpio" -append 'console=ttyS0 quiet panic=-1 rdinit=/init' \
  </dev/null | tee "$work/serial.log"
# QEMU also exits successfully when the guest panics or fails a check.
grep -q '^VM SMOKE PASS' "$work/serial.log"
