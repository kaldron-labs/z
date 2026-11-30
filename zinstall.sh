#!/bin/sh

usage() {
  printf '%s\n' 'Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]' \
    'Clone Z into a new directory and configure it.' \
    '  --directory DIRECTORY  Checkout directory (default: ./z)' \
    '  --depth DEPTH           Clone depth (default: 1)' \
    '  --compiler gcc|clang   Compiler family (default: clang)' \
    '  --scope SCOPE          Install missing dependencies in system, user, or local' \
    '  -s                    Select system scope' \
    '  -u                    Select user scope' \
    '  --non-interactive      Disable prompts (scope defaults to local)' \
    '  -h, --help              Show this help'
}

die() {
  printf 'zinstall: %s\n' "$*" >&2
  exit 1
}

invalid_arguments() {
  usage >&2
  die "$1"
}

# Keep this predicate in sync with zconfig. Both scripts run independently.
find_source_root() {
  root_candidate=$(pwd -P) || return 1
  while :; do
    if [ -f "$root_candidate/CMakeLists.txt" ] &&
       [ -d "$root_candidate/zu/src" ] && [ -d "$root_candidate/zfb/src" ]; then
      printf '%s\n' "$root_candidate"
      return 0
    fi
    [ "$root_candidate" != / ] || return 1
    root_candidate=${root_candidate%/*}
    root_candidate=${root_candidate:-/}
  done
}

install_system_git() {
  manager=
  release=${Z_SETUP_OS_RELEASE:-/etc/os-release}
  for distro in $(sed -n 's/^ID=//p; s/^ID_LIKE=//p' "$release" | tr -d '"'); do
    case $distro in
      debian|ubuntu) candidate=apt-get ;;
      fedora|rhel|centos|rocky|almalinux) candidate=dnf ;;
      arch|manjaro) candidate=pacman ;;
      opensuse*|suse|sles) candidate=zypper ;;
      *) continue ;;
    esac
    if command -v "$candidate" >/dev/null 2>&1; then manager=$candidate; break; fi
  done
  [ -n "$manager" ] || die 'Install Git with your distribution package manager and rerun zinstall.sh.'
  command -v sudo >/dev/null 2>&1 ||
    die 'sudo is unavailable. Install Git and rerun zinstall.sh.'
  case $manager in
    apt-get)
      sudo apt-get --error-on=any update ||
        die 'APT could not refresh its package index. Restore package repository access and rerun zinstall.sh.'
      sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -- git ;;
    dnf) sudo dnf install -y -- git ;;
    pacman) sudo pacman -S --needed --noconfirm -- git ;;
    zypper) sudo zypper --non-interactive install -- git ;;
  esac
}

destination=./z
depth=1
compiler=
position=0
unattended=no
scope=
parse_options=yes
while [ "$#" -gt 0 ]; do
  arg=$1
  shift
  if [ "$parse_options" = yes ]; then
    case $arg in
      -h|--help) usage; exit 0 ;;
      -s) scope=system; continue ;;
      -u) scope=user; continue ;;
      --non-interactive) unattended=yes; continue ;;
      --) parse_options=no; continue ;;
      --directory|--depth|--compiler|--scope)
        case ${1-} in ''|-*) invalid_arguments "$arg requires a value" ;; esac
        arg=$arg=$1
        shift ;;
    esac
    case $arg in
      --directory=*) destination=${arg#*=}; continue ;;
      --depth=*) depth=${arg#*=}; continue ;;
      --compiler=*) compiler=${arg#*=}; case $compiler in gcc|clang) ;; *) invalid_arguments 'compiler must be gcc or clang' ;; esac; continue ;;
      --scope=*)
        scope=${arg#*=}
        case $scope in system|user|local) ;; *) invalid_arguments 'scope must be system, user, or local' ;; esac
        continue ;;
      -*) invalid_arguments "unknown option: $arg" ;;
    esac
  fi
  case $position in
    0) destination=$arg; position=1 ;;
    1) depth=$arg; position=2 ;;
    *) invalid_arguments 'too many arguments' ;;
  esac
done
[ -n "$destination" ] || invalid_arguments 'destination cannot be empty'
case $depth in ''|*[!0-9]*) invalid_arguments 'depth must be a positive integer';; esac
case $depth in *[1-9]*) ;; *) invalid_arguments 'depth must be a positive integer';; esac

if source_root=$(find_source_root); then
  die "already inside a Z checkout; run $source_root/zconfig.sh"
fi

trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
interactive=no
# Open a separate descriptor so a piped script keeps reading source on stdin.
# Put the probe in a subshell because exec redirection failure can exit POSIX sh.
if [ "$unattended" = no ] && ( : </dev/tty ) 2>/dev/null; then
  exec 3<>/dev/tty
  interactive=yes
  printf 'Clone directory [%s]: ' "$destination" >&3
  if IFS= read -r edited <&3 && [ -n "$edited" ]; then
    destination=$edited
  fi
fi

if [ "$interactive" = yes ] && [ -z "$scope" ]; then
  printf 'Dependency scope [local] (system/user/local): ' >&3
  IFS= read -r scope <&3 || scope=
fi
scope=${scope:-local}
case $scope in system|user|local) ;; *) invalid_arguments 'scope must be system, user, or local' ;; esac

# A relative path that starts with a dash must still be a directory operand.
case $destination in
  /*) clone_path=$destination ;;
  *) clone_path=./$destination ;;
esac
[ ! -e "$clone_path" ] && [ ! -L "$clone_path" ] ||
  die "cannot claim new destination: $destination"
PATH="$HOME/.local/.packages/bin:$HOME/.local/bin:$PATH"
export PATH
local_git=no
if ! git --version >/dev/null 2>&1; then
  case $scope in
    system) install_system_git || die 'System-wide Git installation failed.' ;;
    user|local)
      prefix=$HOME/.local
      if [ "$scope" = local ]; then
        mkdir "$clone_path" || die "cannot claim new destination: $destination"
        prefix=$(CDPATH= cd "$clone_path" && pwd -P)/deps
        local_git=yes
      fi
      (
        bootstrap=$(mktemp "${TMPDIR:-/tmp}/z-user-packages.XXXXXXXX") || exit 1
        trap 'rm -f -- "$bootstrap"' EXIT
        curl -fsSL 'https://raw.githubusercontent.com/kaldron-labs/z/main/scripts/install-user-packages.sh' -o "$bootstrap" &&
          sh "$bootstrap" "$prefix" git
      ) || die "Git installation failed in $prefix."
      PATH="$prefix/.packages/bin:$prefix/bin:$PATH" ;;
  esac
  git --version >/dev/null 2>&1 || die 'Git is still unavailable after installation.'
fi

clone_target=$clone_path
if [ "$local_git" = yes ]; then
  clone_target=$(mktemp -d "$clone_path/.checkout.XXXXXXXX") || die 'cannot stage the Git checkout'
  trap 'rm -rf -- "$clone_target"' EXIT
else
  mkdir "$clone_path" || die "cannot claim new destination: $destination"
fi
clone() {
  git clone --depth "$depth" -- https://github.com/kaldron-labs/z "$clone_target"
}
if [ "$interactive" = yes ]; then
  clone <&3 || die "Git clone failed for $destination"
else
  clone || die "Git clone failed for $destination"
fi
if [ "$local_git" = yes ]; then
  find "$clone_target" -mindepth 1 -maxdepth 1 -exec mv -t "$clone_path" -- {} + ||
    die "cannot move the staged checkout into $destination"
  rmdir "$clone_target" || die 'cannot remove the empty checkout staging directory'
  trap - EXIT
fi
CDPATH= cd "$clone_path" || die "cannot enter $destination"
set -- --scope "$scope"
if [ -n "$compiler" ]; then set -- "$@" "--compiler=$compiler"; fi
if [ "$unattended" = yes ]; then set -- "$@" --non-interactive; fi
if [ "$interactive" = yes ]; then
  exec ./zconfig.sh "$@" <&3 3>&-
fi
exec ./zconfig.sh "$@"
