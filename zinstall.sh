#!/bin/sh

usage() {
  printf '%s\n' 'Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]' \
    'Clone Z into a new directory and configure it.' \
    '  --directory DIRECTORY  Checkout directory (default: ./z)' \
    '  --depth DEPTH           Clone depth (default: 1)' \
    '  --compiler gcc|clang   Compiler family (default: clang)' \
    '  -g, --global           Install missing dependencies system-wide' \
    '  --non-interactive      Disable prompts and use provisioned tools' \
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
global_install=no
parse_options=yes
while [ "$#" -gt 0 ]; do
  arg=$1
  shift
  if [ "$parse_options" = yes ]; then
    case $arg in
      -h|--help) usage; exit 0 ;;
      -g|--global) global_install=yes; continue ;;
      --non-interactive) unattended=yes; continue ;;
      --) parse_options=no; continue ;;
      --directory|--depth|--compiler)
        case ${1-} in ''|--*) invalid_arguments "$arg requires a value" ;; esac
        arg=$arg=$1
        shift ;;
    esac
    case $arg in
      --directory=*) destination=${arg#*=}; continue ;;
      --depth=*) depth=${arg#*=}; continue ;;
      --compiler=*) compiler=${arg#*=}; case $compiler in gcc|clang) ;; *) invalid_arguments 'compiler must be gcc or clang' ;; esac; continue ;;
      --*) invalid_arguments "unknown option: $arg" ;;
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

z_user_bin=${MAMBA_ROOT_PREFIX:-$HOME/.local/share/mamba}/bin
PATH="$HOME/.local/bin:$z_user_bin:$PATH"
export PATH
if ! git --version >/dev/null 2>&1; then
  if [ "$global_install" = yes ]; then
    scope=system
  elif [ "$interactive" = yes ]; then
    printf '%s\n' 'The system-wide option installs the git package through the distribution package manager using sudo.' >&3
    printf 'Install missing Git? [user/system/no] ' >&3
    IFS= read -r scope <&3 || scope=
  else
    die 'Git is required. Install it and rerun zinstall.sh.'
  fi
  case $scope in
    user)
      (
        bootstrap=$(mktemp "${TMPDIR:-/tmp}/z-user-packages.XXXXXXXX") || exit 1
        trap 'rm -f -- "$bootstrap"' EXIT
        curl -fsSL 'https://raw.githubusercontent.com/kaldron-labs/z/main/scripts/install-user-packages.sh' -o "$bootstrap" &&
          sh "$bootstrap" git
      ) || die 'User-local Git installation failed.' ;;
    system|global)
      install_system_git || die 'System-wide Git installation failed.' ;;
    *) die 'Git installation declined. Install Git and rerun zinstall.sh.' ;;
  esac
  git --version >/dev/null 2>&1 || die 'Git is still unavailable after installation.'
fi
# A relative path that starts with a dash must still be a directory operand.
case $destination in
  /*) clone_path=$destination ;;
  *) clone_path=./$destination ;;
esac
mkdir "$clone_path" || die "cannot claim new destination: $destination"

clone() {
  git clone --depth "$depth" -- https://github.com/kaldron-labs/z "$clone_path"
}

if [ "$interactive" = yes ]; then
  clone <&3 || die "Git clone failed for $destination"
else
  clone || die "Git clone failed for $destination"
fi
CDPATH= cd "$clone_path" || die "cannot enter $destination"
set --
if [ -n "$compiler" ]; then set -- "$@" "--compiler=$compiler"; fi
if [ "$global_install" = yes ]; then set -- "$@" --global; fi
if [ "$unattended" = yes ]; then set -- "$@" --non-interactive; fi
if [ "$interactive" = yes ]; then
  exec ./zconfig.sh "$@" <&3 3>&-
fi
exec ./zconfig.sh "$@"
