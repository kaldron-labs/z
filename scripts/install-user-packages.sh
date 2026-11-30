#!/bin/sh
set -eu

install_prefix=$1
shift
prefix=$install_prefix/pkg
lock=$install_prefix/.pkg.lock
# Existing environments can contain absolute paths to their installed prefix.
if [ ! -f "$prefix/conda-meta/history" ] &&
   [ -f "$install_prefix/.packages/conda-meta/history" ]; then
  prefix=$install_prefix/.packages
  lock=$install_prefix/.packages.lock
fi
root=${XDG_CACHE_HOME:-$HOME/.cache}/zof/mamba
local_bin=$root/bin
PATH="$local_bin:$PATH"
export PATH
if ! command -v micromamba >/dev/null 2>&1; then
  # Official micromamba release for the supported Linux architectures.
  case $(uname -m) in
    x86_64) asset=linux-64; digest=701f39c06f8e6a670a0e186c8479b9e5c0502a2f0cda6cef65d83bdd2875e8bd ;;
    aarch64) asset=linux-aarch64; digest=3bb56786e21b9b24024f599fe9185b4a59dc3f9f59937a42311ee583adbbb23c ;;
    *) printf '%s\n' 'Install micromamba for your architecture and retry.' >&2; exit 1 ;;
  esac
  command -v curl >/dev/null 2>&1 || { printf '%s\n' 'Install curl or micromamba and retry.' >&2; exit 1; }
  mkdir -p "$local_bin"
  staged=$(mktemp "$local_bin/.micromamba.XXXXXXXX")
  trap 'rm -f -- "$staged"' EXIT
  curl -fsSL "https://github.com/mamba-org/micromamba-releases/releases/download/2.10.0-0/micromamba-$asset" -o "$staged"
  printf '%s  %s\n' "$digest" "$staged" | sha256sum --check --status
  chmod 755 "$staged"
  mv -f "$staged" "$local_bin/micromamba"
fi
mkdir -p -- "$install_prefix"
exec 9>"$lock"
flock 9
operation=create
if [ -f "$prefix/conda-meta/history" ]; then operation=install; fi
package_specs=$prefix/conda-meta/z-package-specs
requested=$(mktemp "$install_prefix/.package-specs.XXXXXXXX")
trap 'rm -f -- "$requested"' EXIT
{
  if [ -f "$package_specs" ]; then cat "$package_specs"; fi
  printf '%s\n' "$@"
} | sort -u >"$requested"
micromamba "$operation" --yes --root-prefix "$root" --prefix "$prefix" \
  --override-channels --channel conda-forge --file "$requested"
mv -f -- "$requested" "$package_specs"

# Conda's GNU compiler packages can ship only target-prefixed frontend names.
machine=$(uname -m)
for compiler in gcc g++; do
  driver="$machine-conda-linux-gnu-$compiler"
  if [ -x "$prefix/bin/$driver" ] && [ ! -e "$prefix/bin/$compiler" ]; then
    ln -s "$driver" "$prefix/bin/$compiler"
  fi
done

# Conda relocates .pc files with literal absolute paths. Escape their paths
# before pkg-config turns them into shell arguments for CMake or a compiler.
case $prefix in
  *[[:blank:]]*)
    escaped_prefix=$(printf '%s\n' "$prefix" | sed 's/[[:blank:]]/\\&/g')
    for directory in lib lib64 share; do
      for metadata in "$prefix/$directory/pkgconfig/"*.pc; do
        [ -f "$metadata" ] && [ ! -L "$metadata" ] || continue
        grep -Fq -- "$prefix" "$metadata" || continue
        staged=$(mktemp "$prefix/$directory/pkgconfig/.package.XXXXXXXX")
        Z_PC_PREFIX="$prefix" Z_PC_ESCAPED_PREFIX="$escaped_prefix" awk '
          BEGIN { prefix = ENVIRON["Z_PC_PREFIX"]; escaped = ENVIRON["Z_PC_ESCAPED_PREFIX"] }
          {
            rest = $0
            while ((i = index(rest, prefix)) != 0) {
              printf "%s%s", substr(rest, 1, i - 1), escaped
              rest = substr(rest, i + length(prefix))
            }
            print rest
          }
        ' "$metadata" >"$staged"
        chmod --reference="$metadata" "$staged"
        mv -f -- "$staged" "$metadata"
      done
    done ;;
esac

# Keep the package manager's metadata separate from existing user files.
# Publish conventional prefix paths while keeping binaries at their installed location.
for directory in bin include lib lib64 share; do
  [ -d "$prefix/$directory" ] || continue
  find "$prefix/$directory" \( -type f -o -type l \) -exec sh -c '
    install_prefix=$1
    prefix=$2
    shift 2
    for source do
      target=$install_prefix/${source#"$prefix/"}
      if [ ! -e "$target" ] && [ ! -L "$target" ]; then
        mkdir -p -- "${target%/*}"
        ln -s -- "$source" "$target" || [ -e "$target" ] || [ -L "$target" ] || exit 1
      fi
    done
  ' sh "$install_prefix" "$prefix" {} +
done
