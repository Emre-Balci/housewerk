#!/usr/bin/env bash
# Makes the release files of the current commit on this machine, without GitHub Actions
# (.github/workflows/release.yml makes the same files there).
#
#   scripts/release-local.sh [--tag vX.Y.Z] [--sign] [--no-docker --housewerk FILE] [--no-gui] [--out DIR]
#
# Everything goes into build/release/ (or DIR): the static musl housewerk-light and housewerk (Alpine container), the
# .deb and .rpm packages (cpack), whose `housewerk` is that static housewerk, the CLI tarball (the same static housewerk),
# and SHA256SUMS. With --sign, SHA256SUMS is signed with `gpg --detach-sign --armor` (your default key) into
# SHA256SUMS.asc.
#
#   --tag vX.Y.Z  the tag you mean to release; it must equal "v" + the VERSION file (else the script stops).
#   --sign        sign SHA256SUMS with gpg. Without it nothing is signed (and the script says so).
#   --no-docker   skip the musl builds (they need docker); then --housewerk must name a static housewerk of this commit
#                 (from `cmake --preset static` in Alpine, or CI's housewerk-static-x86_64 artifact), which the
#                 packages and the tarball carry. housewerk-light is not built.
#   --housewerk FILE  the static housewerk to package instead of building it (with or without --no-docker).
#   --no-gui      build the packages without the window (the `housewerk` package only).
#   --out DIR     output folder instead of build/release.
#
# Docker: if your shell is not in the docker group, run the whole script as
#     sg docker -c "scripts/release-local.sh --tag v0.1.0"
# Refuses to run on a dirty working tree (the files must come from a commit). Needs the submodules checked out.
# It never pushes, uploads or tags anything: create the tag and the GitHub release yourself afterwards.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
tag=""
sign=0
docker_steps=1
gui=1
out="$root/build/release"
static_housewerk=""

usage() { sed -n '2,/^set -euo/p' "${BASH_SOURCE[0]}" | sed '$d' | sed 's/^# \{0,1\}//'; }
die() { echo "release-local.sh: $*" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --tag) [ $# -ge 2 ] || die "--tag needs a value"; tag="$2"; shift ;;
        --sign) sign=1 ;;
        --no-docker) docker_steps=0 ;;
        --no-gui) gui=0 ;;
        --housewerk) [ $# -ge 2 ] || die "--housewerk needs a file"; static_housewerk="$2"; shift ;;
        --out) [ $# -ge 2 ] || die "--out needs a value"; out="$2"; shift ;;
        -h|--help) usage; exit 0 ;;
        *) die "unknown argument '$1' (see --help)" ;;
    esac
    shift
done

cd "$root"
version="$(head -n 1 VERSION | tr -d '[:space:]')"
[ -n "$version" ] || die "VERSION is empty"
if [ -n "$tag" ] && [ "$tag" != "v$version" ]; then
    die "tag '$tag' is not v$version (the VERSION file)"
fi
if [ -n "$(git status --porcelain)" ]; then
    die "the working tree is not clean; commit or stash first"
fi
[ -f external/taktwerk/CMakeLists.txt ] || die "submodules are not checked out (git submodule update --init)"
command -v cpack >/dev/null || die "cpack is required"
if [ "$sign" -eq 1 ]; then command -v gpg >/dev/null || die "--sign needs gpg"; fi
if [ -n "$static_housewerk" ]; then
    [ -f "$static_housewerk" ] || die "--housewerk: $static_housewerk does not exist"
    static_housewerk="$(cd "$(dirname "$static_housewerk")" && pwd)/$(basename "$static_housewerk")"
elif [ "$docker_steps" -eq 0 ]; then
    die "--no-docker needs --housewerk FILE: the packages carry the static housewerk, which only docker builds here"
elif ! { command -v docker >/dev/null && docker info >/dev/null 2>&1; }; then
    die "docker is not usable (try: sg docker -c \"scripts/release-local.sh ...\"), or give --no-docker --housewerk FILE"
fi

mkdir -p "$out"
out="$(cd "$out" && pwd)"
dist="$out/dist"
case "$static_housewerk" in "$out"/*) die "--housewerk: copy $static_housewerk out of $out first (it is emptied)" ;; esac
rm -rf "$dist" "$out/cmake"
mkdir -p "$dist"
commit="$(git rev-parse --short HEAD)"
echo "Releasing $version from commit $commit into $dist"

arch="$(uname -m)"

# 1. The static musl builds (housewerk-light, housewerk), in an Alpine container, unless --no-docker.
if [ "$docker_steps" -eq 1 ]; then
    # The container trusts the certificate authorities this machine trusts: on a network that inspects TLS (a company
    # proxy with its own root certificate), Alpine's own list makes `apk add` fail with "certificate verify failed".
    # The packages stay checked against Alpine's signing keys either way.
    ca_mount=()
    for bundle in /etc/ssl/certs/ca-certificates.crt /etc/pki/tls/certs/ca-bundle.crt; do
        if [ -f "$bundle" ]; then
            ca_mount=(-v "$bundle:/etc/ssl/certs/ca-certificates.crt:ro")
            break
        fi
    done
    build_static=1
    [ -n "$static_housewerk" ] && build_static=0
    docker run --rm "${ca_mount[@]}" -v "$root:/src:ro" -v "$out:/out" -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
        -e VERSION="$version" -e ARCH="$arch" -e BUILD_STATIC="$build_static" alpine:3.20 sh -ec '
            apk add --no-cache build-base cmake ninja git linux-headers file >/dev/null
            git config --global --add safe.directory "*"
            cmake -S /src -B /tmp/b --preset light-static -DHOUSE_BUILD_TESTS=OFF
            cmake --build /tmp/b --target housewerk-light -j4
            file /tmp/b/housewerk-light | grep -Eq "statically linked|static-pie linked"
            if readelf -l /tmp/b/housewerk-light | grep -q INTERP; then echo "not static"; exit 1; fi
            cp /tmp/b/housewerk-light "/out/dist/housewerk-light-${VERSION}-linux-${ARCH}"
            chown "$HOST_UID:$HOST_GID" "/out/dist/housewerk-light-${VERSION}-linux-${ARCH}"
            [ "$BUILD_STATIC" = 1 ] || exit 0
            cmake -S /src -B /tmp/s --preset static -DHOUSE_BUILD_TESTS=OFF
            cmake --build /tmp/s --target housewerk -j4
            file /tmp/s/housewerk | grep -Eq "statically linked|static-pie linked"
            if readelf -l /tmp/s/housewerk | grep -q INTERP; then echo "not static"; exit 1; fi
            cp /tmp/s/housewerk "/out/dist/housewerk-static-${VERSION}-linux-${ARCH}"
            chown "$HOST_UID:$HOST_GID" "/out/dist/housewerk-static-${VERSION}-linux-${ARCH}"
        '
else
    echo "Skipping the musl builds (--no-docker): housewerk-light is NOT built; packaging $static_housewerk"
fi
if [ -z "$static_housewerk" ]; then
    static_housewerk="$dist/housewerk-static-${version}-linux-${arch}"
else
    cp "$static_housewerk" "$dist/housewerk-static-${version}-linux-${arch}"
    chmod 0755 "$dist/housewerk-static-${version}-linux-${arch}"
fi

# 2. .deb and .rpm, carrying the static housewerk (CMake checks it is static and this version). Distribution packages
# have the update check compiled out.
gui_flag=OFF
[ "$gui" -eq 1 ] && gui_flag=ON
cmake -S "$root" -B "$out/cmake" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
      -DHOUSE_UPDATE_CHECK=OFF -DHOUSE_BUILD_TESTS=OFF -DHOUSE_BUILD_LIGHT=OFF -DHOUSE_BUILD_GUI="$gui_flag" \
      -DHOUSE_PACKAGE_PROGRAM="$static_housewerk"
cmake --build "$out/cmake" -j4
(cd "$out/cmake" && cpack)
cp "$out/cmake"/*.deb "$out/cmake"/*.rpm "$dist/"

# 3. The CLI tarball: the same static housewerk and the license.
"$root/packaging/tarball/build.sh" "$static_housewerk" "$dist"

# 4. Checksums, and the signature on request.
(
    cd "$dist"
    rm -f SHA256SUMS SHA256SUMS.asc
    # shellcheck disable=SC2012  # names are ours: no spaces
    sha256sum -- $(ls -1 | LC_ALL=C sort) > SHA256SUMS
    sha256sum -c SHA256SUMS
)
if [ "$sign" -eq 1 ]; then
    gpg --armor --detach-sign --output "$dist/SHA256SUMS.asc" "$dist/SHA256SUMS"
    gpg --verify "$dist/SHA256SUMS.asc" "$dist/SHA256SUMS"
else
    echo "Not signed (use --sign to sign SHA256SUMS with gpg)."
fi
echo
ls -l "$dist"
echo "Done. Nothing was pushed, tagged or uploaded."
