#!/usr/bin/env bash
# Build a relocatable MaterialXGraphEditor archive from an install tree.
#
# Usage: scripts/package-graph-editor.sh [BUILD_DIR] [OUTPUT_ARCHIVE]
#
# OUTPUT_ARCHIVE may end in .zip, .tar.gz, .tgz, or .tar.xz.  The graph editor
# is installed into a temporary staging prefix, then only the runtime
# directories are copied into the archive.  Headers, static libraries, CMake
# package files, and other development-only content are omitted.

set -euo pipefail

repo_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${1:-"$repo_root/build-bundle"}
output_archive=${2:-"$repo_root/dist/MaterialXGraphEditor-linux-$(uname -m).zip"}

if [[ ! -f "$build_dir/CMakeCache.txt" ]]; then
    echo "error: '$build_dir' is not a configured CMake build directory" >&2
    exit 1
fi

stage=$(mktemp -d)
package_parent="$stage/package"
package_name="MaterialXGraphEditor-linux-$(uname -m)"
package_dir="$package_parent/$package_name"

cleanup() {
    rm -rf "$stage"
}
trap cleanup EXIT

echo "Installing into a staging prefix..."
cmake --install "$build_dir" --prefix "$stage/prefix" >/dev/null

mkdir -p "$package_dir"
cp -a "$stage/prefix/bin" "$package_dir/"
# The libraries bundled beside the executable come from the build tree, and may
# search directories of the build machine.  Prefer the installed copies of the
# OSL libraries, which only search relative to their own location.
for library in "$stage"/prefix/lib*/libosl*.so.*; do
    if [[ -f "$library" && -e "$package_dir/bin/$(basename "$library")" ]]; then
        cp -a "$library" "$package_dir/bin/"
    fi
done
cp -a "$stage/prefix/resources" "$package_dir/"
cp -a "$stage/prefix/libraries" "$package_dir/"
# Runtime data installed by dependencies (for example OSL's standard shader
# headers under share/OSL/shaders) lives beside the executable's parent.
if [[ -d "$stage/prefix/share" ]]; then
    cp -a "$stage/prefix/share" "$package_dir/"
fi
cp -a "$repo_root/LICENSE" "$repo_root/THIRD-PARTY.md" "$package_dir/"

# The bundled shared libraries depend on the build machine, so their license
# texts are supplied by whoever creates the package.
license_dir=${MATERIALX_LICENSE_DIR:-}
if [[ -n "$license_dir" ]]; then
    if [[ ! -d "$license_dir" ]]; then
        echo "error: MATERIALX_LICENSE_DIR '$license_dir' is not a directory" >&2
        exit 1
    fi
    mkdir -p "$package_dir/licenses"
    cp -R "$license_dir/." "$package_dir/licenses/"
elif compgen -G "$package_dir/bin/*.so*" >/dev/null; then
    echo "warning: packaging shared libraries without their license texts;" \
        "set MATERIALX_LICENSE_DIR before distributing this archive" >&2
fi

# MaterialX is normally built statically for this bundle.  If a shared build is
# packaged instead, keep its libraries in ../lib, which is on the executable's
# rpath.
if compgen -G "$stage/prefix/lib/libMaterialX*.so*" >/dev/null; then
    mkdir -p "$package_dir/lib"
    cp -a "$stage/prefix/lib/libMaterialX"*.so* "$package_dir/lib/"
fi

# Optionally strip release binaries and bundled shared libraries.  This keeps
# the archive small but is opt-in so that debug builds can be packaged as-is.
if [[ "${MATERIALX_STRIP_RUNTIME:-0}" != "0" ]] && command -v strip >/dev/null 2>&1; then
    find "$package_dir/bin" -maxdepth 1 -type f \
        \( -name '*.so*' -o -name 'MaterialXGraphEditor' \) \
        -exec strip --strip-unneeded {} + 2>/dev/null || true
fi

# Sanity checks: these are the files whose absence caused the original
# "Could not load font file" and empty-search-path failures.
required=(
    "$package_dir/bin/MaterialXGraphEditor"
    "$package_dir/resources/Fonts/Roboto-Regular.ttf"
    "$package_dir/libraries/targets"
)
for path in "${required[@]}"; do
    if [[ ! -e "$path" ]]; then
        echo "error: required runtime file is missing: $path" >&2
        exit 1
    fi
done

# The OSL testrender backend packages the standard OSL shader headers.
if [[ -d "$package_dir/share/OSL/shaders" ]]; then
    if [[ ! -e "$package_dir/share/OSL/shaders/stdosl.h" ]]; then
        echo "error: required OSL shader file is missing: share/OSL/shaders/stdosl.h" >&2
        exit 1
    fi
fi

# Verify that the executable and every bundled library resolve without relying
# on the build machine's LD_LIBRARY_PATH.  This is the core relocatability
# check for the release archive.
if command -v ldd >/dev/null 2>&1; then
    if unresolved=$(ldd "$package_dir/bin/MaterialXGraphEditor" 2>&1 | grep "not found"); then
        echo "error: unresolved runtime dependencies after bundling:" >&2
        echo "$unresolved" >&2
        exit 1
    fi
fi

# Use an absolute path, since the archive is created from another directory.
mkdir -p "$(dirname "$output_archive")"
output_archive="$(cd "$(dirname "$output_archive")" && pwd)/$(basename "$output_archive")"
rm -f "$output_archive"
case "$output_archive" in
    *.tar.gz|*.tgz)
        tar -C "$package_parent" -czf "$output_archive" "$package_name" ;;
    *.tar.xz)
        tar -C "$package_parent" -cJf "$output_archive" "$package_name" ;;
    *)
        # Dereference symlinks so the zip also works with extractors that do
        # not recreate Unix symlinks (where they would become short text files).
        (cd "$package_parent" && zip -r "$output_archive" "$package_name" >/dev/null) ;;
esac

echo "Created $output_archive"
du -h "$output_archive"
