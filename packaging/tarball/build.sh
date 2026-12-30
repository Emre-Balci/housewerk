#!/usr/bin/env bash
# Packs the static `housewerk` (musl, the `static` preset) into the CLI tarball: a relocatable folder with bin/housewerk
# and the license. Being static, it runs on any Linux 4.18 or newer, whatever its C library.
#
#   packaging/tarball/build.sh STATIC-HOUSEWERK [output-dir]      # default output-dir: build/tarball
#
# STATIC-HOUSEWERK is the binary of `cmake --preset static` (or the release's housewerk-static-* file), built from this
# commit: the script checks that it is static (no program interpreter) and that `version` says this VERSION. Building
# it needs Alpine (docker); packing it needs neither docker nor a compiler.
set -euo pipefail

die() { echo "build.sh: $*" >&2; exit 1; }

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
[ $# -ge 1 ] || die "usage: build.sh STATIC-HOUSEWERK [output-dir]"
program="$1"
out="${2:-$root/build/tarball}"
version="$(head -n 1 "$root/VERSION" | tr -d '[:space:]')"
arch="$(uname -m)"

[ -f "$program" ] || die "$program does not exist"
command -v readelf >/dev/null || die "readelf (binutils) is required"
readelf -h "$program" >/dev/null 2>&1 || die "$program is not an ELF program"
if readelf -l --wide "$program" | grep -q INTERP; then
    die "$program is dynamically linked: pack the static housewerk (cmake --preset static)"
fi
said="$("$program" version | head -n 1)"
[ "$said" = "housewerk $version" ] || die "$program says '$said', not 'housewerk $version'"

mkdir -p "$out"
out="$(cd "$out" && pwd)"
name="housewerk-${version}-linux-${arch}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/$name/bin"
cp "$program" "$work/$name/bin/housewerk"
chmod 0755 "$work/$name/bin/housewerk"
strip "$work/$name/bin/housewerk" 2>/dev/null || true
install -m 0644 "$root/LICENSE" "$work/$name/LICENSE"
tar -C "$work" --owner=0 --group=0 -czf "$out/$name.tar.gz" "$name"
ls -l "$out/$name.tar.gz"
