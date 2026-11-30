#!/bin/sh
set -eu

local_bin=$HOME/.local/bin
prefix=${MAMBA_ROOT_PREFIX:-$HOME/.local/share/mamba}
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
operation=create
if [ -d "$prefix/conda-meta" ]; then operation=install; fi
micromamba "$operation" --yes --root-prefix "$prefix" --prefix "$prefix" --override-channels --channel conda-forge "$@"
# Conda's GNU compiler packages can ship only target-prefixed frontend names.
machine=$(uname -m)
for compiler in gcc g++; do
  driver="$machine-conda-linux-gnu-$compiler"
  if [ -x "$prefix/bin/$driver" ] && [ ! -e "$prefix/bin/$compiler" ]; then
    ln -s "$driver" "$prefix/bin/$compiler"
  fi
done
