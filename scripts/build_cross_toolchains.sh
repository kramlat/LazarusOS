#!/usr/bin/env bash
# Build and globally install freestanding ELF cross toolchains (binutils + gcc
# + libgcc) for the fat kernel: x86_64-elf, aarch64-elf, riscv64-elf.
#
#   scripts/build_cross_toolchains.sh [x86_64] [aarch64] [riscv64]   (default: all three)
#   scripts/build_cross_toolchains.sh --prune    remove installed versions other than the host's
#   scripts/build_cross_toolchains.sh --finalize   verify what is installed, set current + ~/.profile (no rebuild)
#
# Each build lands in its own versioned directory, CROSS_ROOT/<gcc>-<commit>
# (e.g. /usr/cross/16.2.1-d564253eb6c8), so old toolchains can be removed
# with --prune or a plain rm -rf.  CROSS_ROOT/current points at the newest
# verified build; put CROSS_ROOT/current/bin on PATH.  Nothing under /usr
# that pacman owns is touched, and only the install steps use sudo.
#
# Version policy: every toolchain is built from the very same gcc commit and
# binutils release as /usr/bin/gcc, and the script verifies the result.
# Rerun it after the system gcc is updated; the new version gets its own directory.
set -euo pipefail

CROSS_ROOT=${CROSS_ROOT:-/usr/cross}
WORK=${WORK:-$HOME/cross-build}
JOBS=${JOBS:-$(nproc)}

HOST_GCC=/usr/bin/gcc
HOST_GCC_VER=$($HOST_GCC -dumpfullversion)
HOST_BINUTILS_VER=$(ld --version | sed -n '1s/.* \([0-9][0-9.]*\)$/\1/p')

# The host gcc is a release-branch snapshot (e.g. 16.2.1+r23+gd564253eb6c8), so
# the exact commit is needed, not a tarball.  Arch encodes it in the package version.
if [ -z "${GCC_COMMIT:-}" ]; then
    GCC_COMMIT=$(pacman -Q gcc 2>/dev/null | sed -n 's/.*+g\([0-9a-f]\{7,\}\)-.*/\1/p' || true)
fi
[ -n "${GCC_COMMIT:-}" ] || { echo "cannot derive the host gcc commit; set GCC_COMMIT=<hash>" >&2; exit 1; }
GCC_BRANCH=releases/gcc-${HOST_GCC_VER%%.*}

# 16.2.1 alone names many different snapshots, so the commit is part of the directory name.
VERSION_DIR=$HOST_GCC_VER-${GCC_COMMIT:0:12}
PREFIX=$CROSS_ROOT/$VERSION_DIR

echo "sudo is needed for the install steps; enter your password when asked."
sudo -v || { echo "sudo authentication failed" >&2; exit 1; }
# Keep the sudo timestamp fresh while the (long) builds run, so installs never stall on a re-prompt.
( while kill -0 $$ 2>/dev/null; do sudo -n -v 2>/dev/null; sleep 50; done ) &
keepalive=$!
trap 'kill $keepalive 2>/dev/null' EXIT

if [ "${1:-}" = "--prune" ]; then
    stale=()
    for d in "$CROSS_ROOT"/*/; do
        d=${d%/}
        if [ -d "$d" ] && [ ! -L "$d" ] && [ "$(basename "$d")" != "$VERSION_DIR" ]; then
            stale+=("$d")
        fi
    done
    if [ ${#stale[@]} -eq 0 ]; then echo "nothing to prune (keeping $VERSION_DIR)"; exit 0; fi
    printf 'will remove:\n'; printf '  %s\n' "${stale[@]}"
    read -r -p "remove these (keeping $VERSION_DIR)? [y/N] " ans
    [ "$ans" = y ] || { echo "aborted"; exit 1; }
    sudo rm -rf -- "${stale[@]}"
    # Drop a dangling "current" link if its target was just removed.
    [ -e "$CROSS_ROOT/current" ] || sudo rm -f "$CROSS_ROOT/current"
    exit 0
fi

FINALIZE=0
if [ "${1:-}" = "--finalize" ]; then FINALIZE=1; shift; fi

targets=("$@")
[ ${#targets[@]} -gt 0 ] || targets=(x86_64 aarch64 riscv64)

declare -A triple=([x86_64]=x86_64-elf [aarch64]=aarch64-elf [riscv64]=riscv64-elf)
# libgcc for the x86_64 kernel must not use the red zone (interrupts would corrupt it).
declare -A target_cflags=([x86_64]="-g -O2 -mno-red-zone")
for t in "${targets[@]}"; do
    [ -n "${triple[$t]:-}" ] || { echo "unknown target: $t" >&2; exit 1; }
done

# gcc must match the host exactly; binutils only by release series (major.minor), because
# a source-built binutils reports a date suffix (2.47.20260726) the packaged one lacks.
series() { printf '%s' "$1" | cut -d. -f1,2; }

check_one() {   # target-triple
    local tgt=$1 got_gcc got_bu
    got_gcc=$("$PREFIX/bin/$tgt-gcc" -dumpfullversion)
    got_bu=$("$PREFIX/bin/$tgt-ld" --version | sed -n '1s/.* \([0-9][0-9.]*\)$/\1/p')
    printf '%-14s gcc %-8s binutils %-14s' "$tgt" "$got_gcc" "$got_bu"
    if [ "$got_gcc" = "$HOST_GCC_VER" ] && [ "$(series "$got_bu")" = "$(series "$HOST_BINUTILS_VER")" ]; then
        echo " matches host"
    else
        echo " DIFFERS from host ($HOST_GCC_VER / $HOST_BINUTILS_VER)"
        return 1
    fi
}

finalize() {   # verify the installed toolchains, then point "current" at them and set up PATH
    echo
    echo "=== version report (host: gcc $HOST_GCC_VER, binutils $HOST_BINUTILS_VER)"
    local status=0 t
    for t in "${targets[@]}"; do
        check_one "${triple[$t]}" || status=1
    done
    if [ $status -ne 0 ]; then
        echo "version mismatch: $CROSS_ROOT/current NOT updated" >&2
        return 1
    fi
    sudo mkdir -p "$CROSS_ROOT"
    sudo ln -sfn "$PREFIX" "$CROSS_ROOT/current"
    echo "installed in $PREFIX ; $CROSS_ROOT/current now points to it"
    # The login-shell PATH entry goes through the stable "current" link, so it is added once and
    # never needs editing when a newer version is installed.  Guarded to stay idempotent.
    local profile=$HOME/.profile
    if ! grep -qsF "$CROSS_ROOT/current/bin" "$profile"; then
        {
            printf '\n# Added by build_cross_toolchains.sh: freestanding cross toolchains\n'
            printf 'export PATH="%s/current/bin:$PATH"\n' "$CROSS_ROOT"
        } >> "$profile"
        echo "added $CROSS_ROOT/current/bin to $profile (takes effect at next login)"
    else
        echo "$profile already has $CROSS_ROOT/current/bin"
    fi
    echo "remove old versions: $0 --prune"
}

# --finalize: verify what is already installed and set current/.profile, no rebuild.
if [ $FINALIZE -eq 1 ]; then finalize; exit $?; fi

echo "host gcc      : $HOST_GCC_VER (commit $GCC_COMMIT, branch $GCC_BRANCH)"
echo "host binutils : $HOST_BINUTILS_VER"
echo "targets       : ${targets[*]}"
echo "prefix        : $PREFIX     work dir: $WORK     jobs: $JOBS"

missing=()
for t in make gcc g++ git curl tar xz bison flex makeinfo sudo; do
    command -v "$t" >/dev/null || missing+=("$t")
done
for lib in gmp mpfr mpc; do
    pkg-config --exists "$lib" 2>/dev/null || ls /usr/include/"$lib"*.h >/dev/null 2>&1 || missing+=("lib$lib headers")
done
if [ ${#missing[@]} -gt 0 ]; then
    echo "missing build requirements: ${missing[*]}" >&2
    echo "on Arch: sudo pacman -S --needed base-devel git curl texinfo gmp mpfr libmpc" >&2
    exit 1
fi

# Clean the build trees so a failed or stale earlier run can never leak into this one.
# Sources (downloads, the gcc clone) are kept.  Refuse obviously dangerous WORK values.
case "$WORK" in
    ""|/|"$HOME"|/usr|/usr/*|/home|/tmp) echo "refusing to clean unsafe WORK=$WORK" >&2; exit 1 ;;
esac
rm -rf -- "$WORK/build"
mkdir -p "$WORK/src" "$WORK/build"

# The tarball is binutils-X.Y.tar.xz for older releases and binutils-X.Y.0.tar.xz (then .1 ...) for newer ones, and a distribution's
# `ld --version` reports X.Y either way: try the reported name, then X.Y.0. BINUTILS_SRC is the directory it unpacks to.
fetch_binutils() {
    local v=$HOST_BINUTILS_VER cand
    for cand in "$v" "$v.0"; do
        [ "$cand" = "$v.0" ] && [ "$(printf '%s' "$v" | tr -cd . | wc -c)" -ne 1 ] && continue   # only X.Y gets the .0 form
        BINUTILS_SRC=$WORK/src/binutils-$cand
        [ -d "$BINUTILS_SRC" ] && return
        if curl -fL --retry 3 -o "$WORK/src/binutils-$cand.tar.xz" "https://ftp.gnu.org/gnu/binutils/binutils-$cand.tar.xz"; then
            tar -C "$WORK/src" -xf "$WORK/src/binutils-$cand.tar.xz"
            return
        fi
    done
    echo "cannot download binutils $v from ftp.gnu.org" >&2
    return 1
}

# binutils turns -shared and -pie off for every embedded riscv*-elf target. The fat PEF64 fragments of riscv64 are linked as shared
# objects (scripts/elf2pef.pl), so switch it on: the same two lines the other targets get. Safe to repeat.
enable_riscv_shared() {
    perl -0pi -e 's/case "\$target" in\s+riscv\*-elf\)\s+;;\s+\*\)\s+(GENERATE_SHLIB_SCRIPT=yes\s+GENERATE_PIE_SCRIPT=yes)\s+;;\s+esac/$1/' \
        "$BINUTILS_SRC/ld/emulparams/elf32lriscv-defs.sh"
}

fetch_gcc_host_commit() {
    if [ ! -d "$WORK/src/gcc-git" ]; then
        git clone --filter=blob:none --single-branch --branch "$GCC_BRANCH" \
            https://gcc.gnu.org/git/gcc.git "$WORK/src/gcc-git"
    fi
    git -C "$WORK/src/gcc-git" checkout -q "$GCC_COMMIT"
    (cd "$WORK/src/gcc-git" && contrib/download_prerequisites >/dev/null 2>&1 || true)
}

build_one() {   # short-name
    local t=$1 tgt=${triple[$1]}
    local bsrc=$BINUTILS_SRC gsrc=$WORK/src/gcc-git
    local cflags=${target_cflags[$t]:--g -O2}
    export PATH="$PREFIX/bin:$PATH"
    [ "$t" = riscv64 ] && enable_riscv_shared

    echo "=== $tgt: binutils"
    mkdir -p "$WORK/build/$tgt-binutils" && cd "$WORK/build/$tgt-binutils"
    "$bsrc/configure" --target="$tgt" --prefix="$PREFIX" --disable-nls --disable-werror \
        --disable-multilib --with-sysroot
    make -j"$JOBS"
    sudo make install

    echo "=== $tgt: gcc (C only, freestanding) + libgcc"
    mkdir -p "$WORK/build/$tgt-gcc" && cd "$WORK/build/$tgt-gcc"
    "$gsrc/configure" --target="$tgt" --prefix="$PREFIX" --disable-nls --disable-multilib \
        --enable-languages=c --without-headers --with-newlib --disable-shared \
        --disable-threads --disable-libssp --disable-libquadmath --disable-libgomp \
        --disable-libatomic --disable-libsanitizer
    make -j"$JOBS" all-gcc all-target-libgcc CFLAGS_FOR_TARGET="$cflags"
    sudo make install-gcc install-target-libgcc
}

fetch_binutils
fetch_gcc_host_commit

for t in "${targets[@]}"; do
    build_one "$t"
done

finalize
exit $?
