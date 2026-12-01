#!/bin/sh
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 AnyPS5 Desktop contributors
#
# Usage: ps3-built-with.sh <system> <folder>
#
# Writes <folder>/built-with.txt, the paragraph of SOURCE-ps3.txt that says what parallel-ps3 was
# built with on <system> (linux-x64, windows-x64 or macos-arm64): the image or toolchain, and each
# library from outside the core's tree that is linked into the core, by package name and version,
# with the address its source is fetched from (tools/package_release.py --ps3-built-with). Every
# address it names is checked to answer, so a package whose source is gone fails here rather than
# being named; the toolchain PPA deletes superseded sources, so for GCC's runtime it names GCC's
# release always and the PPA's source package only while the PPA still has it. On Windows it also
# copies the licences those packages install to <folder>/licences.
#
# Run where the core is built and before it is built, so the versions are the ones it links:
# inside PS3_LINUX_IMAGE on Linux, in MSYS2's clang64 shell on Windows, and after xcode-select on
# macOS, from the folder that holds the core's checkout as ps3 (.github/workflows/ps3-core.yml).
set -eu

system="$1"
folder="$2"
text="$folder/built-with.txt"
mkdir -p "$folder"

answers() {
    curl -fsIL --retry 3 -o /dev/null "$1" || { echo "the source of $2 is not at $1" >&2; exit 1; }
}

known() {
    if [ -z "$2" ]; then
        echo "found no $1" >&2
        exit 1
    fi
}

case "$system" in
linux-x64)
    llvm="$(sed -n 's/^set(LLVM_PACKAGE_VERSION \(.*\))$/\1/p' /opt/llvm/lib/cmake/llvm/LLVMConfig.cmake)"
    if [ "$llvm" != "$STATIC_LLVM_VER" ]; then
        echo "/opt/llvm is LLVM $llvm, not the image's STATIC_LLVM_VER $STATIC_LLVM_VER" >&2
        exit 1
    fi
    llvm_source="https://github.com/llvm/llvm-project/releases/download/llvmorg-$llvm/llvm-project-$llvm.src.tar.xz"
    answers "$llvm_source" "LLVM $llvm"
    {
        echo "On Linux the core is built in the Docker image $PS3_LINUX_IMAGE"
        echo "(the core's own CI image) with $CLANGXX_BINARY. Linked into the core from that image:"
        echo "- LLVM $llvm, which the image builds from LLVM's release source into /opt/llvm."
        echo "  Source: $llvm_source"
    } > "$text"
    for archive in libstdc++.a libgcc.a libgcc_eh.a; do
        path="$(readlink -f "$("$CLANGXX_BINARY" -print-file-name="$archive")")"
        package="$(dpkg -S "$path" | cut -d: -f1)"
        known "package for $archive ($path)" "$package"
        version="$(dpkg-query -W -f '${Version}' "$package")"
        source_package="$(dpkg-query -W -f '${source:Package}' "$package")"
        source_version="$(dpkg-query -W -f '${source:Version}' "$package")"
        known "version of $package" "$version"
        gcc="$(echo "${source_version#*:}" | cut -d- -f1)"
        gcc_source="https://ftp.gnu.org/gnu/gcc/gcc-$gcc/gcc-$gcc.tar.xz"
        answers "$gcc_source" "GCC $gcc"
        echo "- $archive from the Ubuntu package $package $version, built from the source package" >> "$text"
        echo "  $source_package $source_version of ppa:ubuntu-toolchain-r/test, which is GCC $gcc." >> "$text"
        echo "  Source: $gcc_source" >> "$text"
        ppa="https://launchpad.net/~ubuntu-toolchain-r/+archive/ubuntu/test/+sourcefiles/$source_package/$source_version/${source_package}_${source_version#*:}.dsc"
        if curl -fsIL --retry 3 -o /dev/null "$ppa"; then
            echo "  The PPA's source package, with Ubuntu's changes: $ppa" >> "$text"
        fi
    done
    ;;
windows-x64)
    {
        echo "On Windows the core is built under MSYS2's clang64 with its clang, from MSYS2's packages"
        echo "as they were when it was built. Linked into the core statically from these packages:"
    } > "$text"
    mkdir -p "$folder/licences"
    for name in llvm compiler-rt libc++ libunwind zlib zstd libwinpthread crt; do
        package="mingw-w64-clang-x86_64-$name"
        version="$(pacman -Q "$package" | cut -d' ' -f2)"
        known "installed $package" "$version"
        base="$(sed -n '/^%BASE%$/{n;p;}' "/var/lib/pacman/local/$package-$version/desc")"
        known "source package of $package" "$base"
        source="https://repo.msys2.org/mingw/sources/$base-$version.src.tar.zst"
        answers "$source" "$package $version"
        echo "- $package $version. Source: $source" >> "$text"
        pacman -Ql "$package" | awk '$2 ~ /\/share\/licenses\/.+[^\/]$/ { print $2 }' > "$folder/files.txt"
        if [ ! -s "$folder/files.txt" ]; then
            echo "$package installs no licence" >&2
            exit 1
        fi
        while read -r file; do
            copy="$folder/licences/$name-$(basename "$file")"
            if [ -e "$copy" ]; then
                echo "$package installs two licences named $(basename "$file")" >&2
                exit 1
            fi
            cp "$file" "$copy"
        done < "$folder/files.txt"
    done
    rm "$folder/files.txt"
    ;;
macos-arm64)
    clang="$(sed -n 's/^LLVM_COMMIT=\([0-9a-f]\{40\}\)$/\1/p' ps3/.ci/build-macos-libretro.sh)"
    if ! echo "$clang" | grep -qx '[0-9a-f]\{40\}'; then
        echo "found no LLVM_COMMIT in ps3/.ci/build-macos-libretro.sh" >&2
        exit 1
    fi
    {
        echo "On macOS the core is built with a clang that its build script compiles from"
        echo "https://github.com/llvm/llvm-project at commit $clang, using the SDK of"
        echo "Xcode $(xcodebuild -version | sed -n 's/^Xcode //p') on macOS $(sw_vers -productVersion). No library from"
        echo "outside the core's tree is linked into it: its LLVM is built from the tree, in the source"
        echo "archive, and the rest is macOS's own."
    } > "$text"
    ;;
*)
    echo "no system $system" >&2
    exit 1
    ;;
esac
cat "$text"
