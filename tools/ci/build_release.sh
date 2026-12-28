#!/usr/bin/env bash
# Build one release package without game data, as the GitHub workflow does
# (.github/workflows/build.yml). Runs inside the target's container, see
# docs/port.md, "Automatic builds":
#
#   tools/ci/build_release.sh linux|windows|miyoo-uclibc|miyoo-musl|retrofw
#
# Output: dist/ci/astro-assembler-<target>.tar.gz, .zip or .opk. The
# folder or README.txt inside carries the version. JOBS: parallel compile jobs (default: all processors).
set -euo pipefail

target=${1:?usage: build_release.sh linux|windows|miyoo-uclibc|miyoo-musl|retrofw}
root=$(cd "$(dirname "$0")/../.." && pwd)
build=$root/build/ci/$target
out=$root/dist/ci
jobs=${JOBS:-$(nproc)}

# SDL3 for the PC packages, checked against these sums.
sdl_version=3.4.22
sdl_src_sha=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
sdl_mingw_sha=ae41d22d9ce52214e9d691415caaa1205d9e3eedd0a903a87b0202dba73975c0

# The SDK of RetroFW 2.3. It is published without a checksum: this is the sum
# of the file as downloaded on 2026-12-28.
retrofw_url=https://github.com/retrofw/retrofw.github.io/releases/download/v2.3/mipsel-RetroFW-linux-uclibc_sdk-buildroot.tar.gz
retrofw_sha=8ceda398f9f4ba6d64c3c48c8699c0d6b2617090ca3a56db1a547ad7d5e0b80a

die() { echo "build_release: $*" >&2; exit 1; }

# The checkout belongs to another user inside a container; accept it for the
# git calls made from here only. (In a file: the older git in the Miyoo images
# ignores safe.directory in GIT_CONFIG_COUNT variables.)
GIT_CONFIG_GLOBAL=$(mktemp)
export GIT_CONFIG_GLOBAL
trap 'rm -f "$GIT_CONFIG_GLOBAL"' EXIT
printf '[safe]\n\tdirectory = %s\n' "$root" > "$GIT_CONFIG_GLOBAL"
version=$(git -C "$root" describe --tags --exclude latest --always --dirty) || die "git gives no version"
echo "version $version"

fetch() {           # <url> <sha256> <folder>: download, check and unpack
    [ -d "$3" ] && return
    mkdir -p "$root/build/ci"
    local tmp
    tmp=$(mktemp -d "$root/build/ci/fetch.XXXXXX")
    curl -fsSL --retry 3 -o "$tmp/file.tar.gz" "$1"
    echo "$2  $tmp/file.tar.gz" | sha256sum -c - || die "wrong checksum for $1"
    mkdir "$tmp/files"
    tar -xzf "$tmp/file.tar.gz" -C "$tmp/files" --strip-components=1 --no-same-owner
    mv "$tmp/files" "$3"
    rm -r "$tmp"
}

fetch_sdl() {       # <file name> <sha256>: unpack into $sdl
    sdl=$root/build/ci/$1
    fetch "https://github.com/libsdl-org/SDL/releases/download/release-$sdl_version/$1.tar.gz" "$2" "$sdl"
}

compile() {         # <preset> [cmake options]
    local preset=$1
    shift
    cmake -S "$root" --preset "$preset" -B "$build" "$@"
    cmake --build "$build" -j "$jobs"
}

package() {         # <platform> [make_package.py options]
    local stage
    stage=$(mktemp -d "$root/build/ci/pack.XXXXXX")
    python3 "$root/tools/make_package.py" "$1" --no-assets --version "$version" --build-dir "$build" -o "$stage" "${@:2}"
    mkdir -p "$out"
    local f
    f=$(echo "$stage"/astro-assembler-*)
    case $f in
        *.tar.gz) mv "$f" "$out/astro-assembler-$target.tar.gz" ;;
        *.opk) mv "$f" "$out/astro-assembler-$target.opk" ;;
        *.zip) mv "$f" "$out/astro-assembler-$target.zip" ;;
        *) die "no package made" ;;
    esac
    rmdir "$stage"
}

# (Below, grep -q reads from a variable: in a pipe it stops at the first match,
# and with pipefail the writer's broken pipe would count as a failure.)
# The program must be for the handheld's processor (ARMv5, no FPU) and need
# only libraries that the firmware's SDK has.
check_miyoo() {     # <program> <libc>
    local re=/opt/miyoo/bin/arm-linux-readelf attributes
    [ -f "$1" ] || die "$1 was not built (no SDL 1.2 in the SDK?)"
    attributes=$($re -A "$1")
    grep -E 'Tag_CPU_arch:|Tag_FP_arch|Tag_ABI_VFP_args' <<<"$attributes" || true
    grep -q 'Tag_CPU_arch: v5TE' <<<"$attributes" || die "not an ARMv5TE program"
    if grep -qE 'Tag_FP_arch|Tag_ABI_VFP_args' <<<"$attributes"; then die "uses an FPU"; fi
    $re -l "$1" | grep -i "interpreter: .*$2" || die "not linked for $2"
    check_libraries "$1" $re "$(/opt/miyoo/bin/arm-linux-gcc --print-sysroot)"
}

# RetroFW: 32-bit little-endian MIPS, with the SDK's calling convention.
check_retrofw() {   # <program>
    local re=$sdk/bin/mipsel-linux-readelf header
    [ -f "$1" ] || die "$1 was not built (no SDL 1.2 in the SDK?)"
    header=$($re -h "$1")
    grep -E 'Data:|Machine:|Flags:' <<<"$header"
    grep -q 'little endian' <<<"$header" || die "not little-endian"
    grep -qE 'Flags:.*o32, mips32$' <<<"$header" || die "not a MIPS32 program"
    $re -l "$1" | grep 'interpreter: .*uClibc' || die "not linked for uClibc"
    check_libraries "$1" "$re" "$("$sdk/bin/mipsel-linux-gcc" --print-sysroot)"
}

check_libraries() { # <program> <readelf> <sysroot>
    local re=$2 sysroot=$3 lib
    for lib in $($re -d "$1" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
        [ -e "$sysroot/lib/$lib" ] || [ -e "$sysroot/usr/lib/$lib" ] || die "$lib is not in the SDK"
        echo "needs $lib"
    done
}

case $target in
linux)
    fetch_sdl SDL3-$sdl_version $sdl_src_sha
    if [ ! -e "$sdl/install/lib/libSDL3.so.0" ]; then
        cmake -S "$sdl" -B "$sdl/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_INSTALL_PREFIX="$sdl/install" -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
        cmake --build "$sdl/build" -j "$jobs"
        cmake --install "$sdl/build" >/dev/null
    fi
    compile linux -DCMAKE_PREFIX_PATH="$sdl/install" -DASTRO_SDL2=OFF -DASTRO_SDL1=OFF
    package linux --sdl-license "$sdl/LICENSE.txt"
    files=$(tar -tzf "$out/astro-assembler-linux.tar.gz")
    grep -q '/lib/libSDL3.so.0$' <<<"$files" || die "SDL3 is not in the package"
    ;;
windows)
    fetch_sdl SDL3-devel-$sdl_version-mingw $sdl_mingw_sha
    compile mingw "-DMINGW_ROOT=/usr/x86_64-w64-mingw32;$sdl/x86_64-w64-mingw32"
    package windows --sdl-license "$sdl/LICENSE.txt"
    ;;
miyoo-uclibc | miyoo-musl)
    compile miyoo
    check_miyoo "$build/astro-sdl1" "${target#miyoo-}"
    package miyoo --libc "${target#miyoo-}"
    ;;
retrofw)
    sdk=$root/build/ci/retrofw-sdk
    fetch $retrofw_url $retrofw_sha "$sdk"
    "$sdk/relocate-sdk.sh"
    export RETROFW_ROOT=$sdk
    compile retrofw -DRETROFW_ROOT="$sdk"
    check_retrofw "$build/astro-sdl1"
    package retrofw
    ;;
*)
    die "unknown target $target"
    ;;
esac
ls -l "$out"/astro-assembler-"$target".*
