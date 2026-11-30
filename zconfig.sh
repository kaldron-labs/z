#!/bin/sh
set -eu

source_root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
# shellcheck source=scripts/user-dependencies.sh
. "$source_root/scripts/user-dependencies.sh"
use_user_dependencies
unattended=no
scope=
need_scope=no
skip_config_value=no
configure_options=no
for arg do
  if [ "$skip_config_value" = yes ]; then skip_config_value=no; continue; fi
  if [ "$need_scope" = yes ]; then
    case $arg in ''|-*) printf 'zconfig: --scope requires a value\n' >&2; exit 1 ;; esac
    arg=--scope=$arg
    need_scope=no
  fi
  case $arg in
    --) configure_options=yes; break ;;
    -h|--help) cat "$source_root/scripts/zconfig-help.txt"; exit 0 ;;
    --non-interactive) unattended=yes ;;
    --scope) need_scope=yes ;;
    --scope=*)
      scope=${arg#*=}
      case $scope in
        system|user|local) ;;
        *) printf 'zconfig: scope must be system, user, or local\n' >&2; exit 1 ;;
      esac ;;
    -s) scope=system ;;
    -u) scope=user ;;
    --target|--compiler|-a|--architecture|--build|--build-dir|--toolchain|--build-tools-dir|\
    --prefix|--components|--disable-components|--profile|--test-modules|--integration-modules|\
    --interop-modules|--example-modules|--benchmark-modules)
      configure_options=yes; skip_config_value=yes ;;
    -g|--global|--global=*) printf 'zconfig: unknown option: %s\n' "$arg" >&2; exit 1 ;;
    *) configure_options=yes ;;
  esac
done
if [ "$need_scope" = yes ]; then printf 'zconfig: --scope requires a value\n' >&2; exit 1; fi
if [ "$unattended" = no ] && ( : </dev/tty ) 2>/dev/null; then
  exec 3<>/dev/tty
  if [ -z "$scope" ]; then
    printf 'Dependency scope [local] (system/user/local): ' >&3
    IFS= read -r scope <&3 || scope=
    case $scope in
      ''|system|user|local) ;;
      *) printf 'zconfig: scope must be system, user, or local\n' >&2; exit 1 ;;
    esac
  fi
  if [ "$configure_options" = no ]; then
    printf 'Compiler [clang]: ' >&3
    IFS= read -r compiler <&3 || compiler=
    printf 'Build [release]: ' >&3
    IFS= read -r build <&3 || build=
    printf 'Components [foundation]: ' >&3
    IFS= read -r components <&3 || components=
    printf 'Profile [consumer]: ' >&3
    IFS= read -r profile <&3 || profile=
    set -- "--compiler=${compiler:-clang}" "--build=${build:-release}" \
      "--components=${components:-foundation}" "--profile=${profile:-consumer}"
  fi
  exec 3>&-
fi
scope=${scope:-local}

"$source_root/scripts/setup-deps" --cmake-only --scope "$scope"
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
  set -- --compiler "$compiler" --scope "$scope"
  while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/selection"
  "$source_root/scripts/setup-deps" "$@"
else
  "$source_root/scripts/setup-deps" --ninja-only --scope "$scope"
fi

use_user_dependencies
use_scope_python "$scope"
use_scope_pkg_config
set -- -S "$source_root" -B "$build_dir" -G Ninja
while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/selection"
while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/configure"
cmake "$@" "-DZ_DEPENDENCY_PREFIX_PATH=${CMAKE_PREFIX_PATH-}" \
  "-DZ_DEPENDENCY_PKG_CONFIG_PATH=${PKG_CONFIG_PATH-}" \
  "-DZ_DEPENDENCY_PYTHON_EXECUTABLE=$z_python" \
  "-DZ_DEPENDENCY_PKG_CONFIG=$z_pkg_config_env"
