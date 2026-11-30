#!/bin/sh
set -eu

source_root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
# shellcheck source=scripts/user-dependencies.sh
. "$source_root/scripts/user-dependencies.sh"
use_user_dependencies
unattended=no
global_install=no
for arg do
  case $arg in
    --) break ;;
    -h|--help) cat "$source_root/scripts/zconfig-help.txt"; exit 0 ;;
    --non-interactive) unattended=yes ;;
    -g|--global) global_install=yes ;;
  esac
done

install_deps=
if [ "$unattended" = no ] && ( : </dev/tty ) 2>/dev/null; then
  install_deps=--install
  if [ "$#" -eq 0 ]; then
    exec 3<>/dev/tty
    printf 'Compiler [clang]: ' >&3
    IFS= read -r compiler <&3 || compiler=
    printf 'Build [release]: ' >&3
    IFS= read -r build <&3 || build=
    printf 'Components [foundation]: ' >&3
    IFS= read -r components <&3 || components=
    printf 'Profile [consumer]: ' >&3
    IFS= read -r profile <&3 || profile=
    exec 3>&-
    set -- "--compiler=${compiler:-clang}" "--build=${build:-release}" \
      "--components=${components:-foundation}" "--profile=${profile:-consumer}"
  fi
fi

[ "$global_install" = no ] || install_deps=--global
"$source_root/scripts/setup-deps" --cmake-only ${install_deps:+"$install_deps"}
use_user_dependencies

scratch=$(mktemp -d "${TMPDIR:-/tmp}/z-configure.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
trap 'exit 1' HUP INT TERM
cmake "-DZ_CLI_SOURCE=$source_root" "-DZ_CLI_CWD=$(pwd -P)" "-DZ_CLI_OUTPUT=$scratch" \
  -P "$source_root/cmake/ZConfigureCLI.cmake" -- "$@"
{
  IFS= read -r host
  IFS= read -r target
  IFS= read -r compiler
  IFS= read -r build_dir
} < "$scratch/host"

if [ "$target" = "$host" ]; then
  set -- --compiler "$compiler"
  if [ -n "$install_deps" ]; then set -- "$@" "$install_deps"; fi
  while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/selection"
  "$source_root/scripts/setup-deps" "$@"
else
  "$source_root/scripts/setup-deps" --ninja-only ${install_deps:+"$install_deps"}
fi

use_user_dependencies
set -- -S "$source_root" -B "$build_dir" -G Ninja
while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/selection"
while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/configure"
cmake "$@"
