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
prompt_compiler=yes
prompt_build=yes
prompt_coverage=yes
prompt_profiling=yes
prompt_components=yes
prompt_profile=yes
for arg do
  if [ "$skip_config_value" = yes ]; then skip_config_value=no; continue; fi
  if [ "$need_scope" = yes ]; then
    case $arg in ''|-*) printf 'zconfig: --scope requires a value\n' >&2; exit 1 ;; esac
    arg=--scope=$arg
    need_scope=no
  fi
  case ${arg%%=*} in
    --compiler|-L) prompt_compiler=no ;;
    --build|-d) prompt_build=no ;;
    --build-coverage|--no-build-coverage|-C) prompt_coverage=no ;;
    --build-profiling|--no-build-profiling|-p) prompt_profiling=no ;;
    -D) prompt_compiler=no; prompt_build=no ;;
    --components) prompt_components=no ;;
    --profile) prompt_profile=no ;;
  esac
  case $arg in
    --) break ;;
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
      skip_config_value=yes ;;
    -g|--global|--global=*) printf 'zconfig: unknown option: %s\n' "$arg" >&2; exit 1 ;;
  esac
done
if [ "$need_scope" = yes ]; then printf 'zconfig: --scope requires a value\n' >&2; exit 1; fi
offer_system=no
if [ "$unattended" = no ] && [ -t 0 ] && ( : </dev/tty ) 2>/dev/null; then
  offer_system=yes
  exec 3<>/dev/tty
  choose() { sh "$source_root/zinstall.sh" --select-z-choice "$@"; }
  choose_from_file() {
    menu_title=$1
    shift
    while IFS= read -r choice; do set -- "$@" "$choice"; done
    choose "$menu_title" "$@"
  }
  if [ -z "$scope" ]; then
    scope=$(choose 'Dependency scope' local user system)
  fi
  if [ "$prompt_compiler" = yes ]; then
    compiler=$(choose 'Compiler' clang gcc)
    set -- "--compiler=$compiler" "$@"
  fi
  if [ "$prompt_build" = yes ]; then
    build=$(choose 'Build' release debug)
    set -- "--build=$build" "$@"
  fi
  if [ "$prompt_coverage" = yes ]; then
    coverage=$(choose 'Coverage' off on)
    if [ "$coverage" = on ]; then set -- --build-coverage "$@"; fi
  fi
  if [ "$prompt_profiling" = yes ]; then
    profiling=$(choose 'Profiling' off on)
    if [ "$profiling" = on ]; then set -- --build-profiling "$@"; fi
  fi
  if [ "$prompt_components" = yes ]; then
    components=$(choose_from_file 'Components' < "$source_root/scripts/zconfig-components.txt")
    if [ "$components" = custom ]; then
      printf 'Component or bundle names (comma-separated): ' >&3
      IFS= read -r components <&3
    fi
    set -- "--components=$components" "$@"
  fi
  if [ "$prompt_profile" = yes ]; then
    profile=$(choose_from_file 'Profile' < "$source_root/scripts/zconfig-profiles.txt")
    set -- "--profile=$profile" "$@"
  fi
  exec 3>&-
fi
scope=${scope:-local}

prepare_dependencies() {
  if [ "$offer_system" = yes ] && [ "$scope" != system ]; then
    set -- --offer-system-packages "$@"
  fi
  "$source_root/scripts/setup-deps" --scope "$scope" "$@"
}

prepare_dependencies --cmake-only
use_user_dependencies

scratch=$(mktemp -d "${TMPDIR:-/tmp}/z-configure.XXXXXXXX")
build_selection=
trap 'rm -rf -- "$scratch"; if [ -n "$build_selection" ]; then rm -f -- "$build_selection"; fi' EXIT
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
  while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/selection"
  prepare_dependencies "$@"
else
  prepare_dependencies --ninja-only
fi

use_user_dependencies
use_scope_pkg_config
set -- --fresh -S "$source_root" -B "$build_dir" -G Ninja
while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/selection"
while IFS= read -r option; do set -- "$@" "$option"; done < "$scratch/configure"
cmake "$@" "-DZ_DEPENDENCY_PREFIX_PATH=${CMAKE_PREFIX_PATH-}" \
  "-DZ_DEPENDENCY_PKG_CONFIG_PATH=${PKG_CONFIG_PATH-}" \
  "-DZ_DEPENDENCY_PKG_CONFIG=$z_pkg_config_env"

# Record only a successful native configuration. An external build can also
# be configured with a read-only source checkout and selected via Z_BUILD_DIR.
if [ "$target" = "$host" ] && mkdir -p -- "$source_root/build" 2>/dev/null &&
   build_selection=$(mktemp "$source_root/build/.z-build-dir.XXXXXXXX" 2>/dev/null); then
  printf '%s\n' "$build_dir" > "$build_selection"
  mv -fT -- "$build_selection" "$source_root/build/.z-build-dir"
  build_selection=
fi
