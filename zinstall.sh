#!/bin/sh

usage() {
  printf '%s\n' 'Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]' \
    'Clone or update Z, then configure it.' \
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

# The bootstrap also provides the menu to the checkout's zconfig.sh.
# Choices can include a " - description" suffix. Return the value alone.
select_z_choice() (
  title=$1
  shift
  count=$#
  selected=1
  yes_no=no
  if [ "$count" -eq 2 ] && [ "$1" = yes ] && [ "$2" = no ]; then yes_no=yes; fi
  exec 3<>/dev/tty

  draw_choices() {
    index=0
    for choice do
      index=$((index + 1))
      if [ "$index" -eq "$selected" ]; then marker='>'; else marker=' '; fi
      printf '%s %s. %s\n' "$marker" "$index" "$choice" >&3
    done
  }

  size=$(stty size <&3) || exit 1
  rows=${size% *}
  columns=${size#* }
  min_columns=40
  if [ "${#title}" -ge "$min_columns" ]; then min_columns=$((${#title} + 1)); fi
  for choice do
    # Leave one column free after the numbered label to avoid wrapping.
    width=$((${#choice} + 6))
    if [ "$width" -gt "$min_columns" ]; then min_columns=$width; fi
  done
  if [ "${TERM:-dumb}" = dumb ] ||
     { [ "$columns" -gt 0 ] && [ "$columns" -lt "$min_columns" ]; } ||
     { [ "$rows" -gt 0 ] && [ "$rows" -le "$((count + 3))" ]; }; then
    printf '%s\n' "$title" >&3
    draw_choices "$@"
    while :; do
      printf 'Type a choice [1] and press Enter: ' >&3
      IFS= read -r key <&3 || exit 1
      case $key in
        '') break ;;
        [1-9]) if [ "$key" -le "$count" ]; then selected=$key; break; fi ;;
        y|Y) if [ "$yes_no" = yes ]; then selected=1; break; fi ;;
        n|N) if [ "$yes_no" = yes ]; then selected=2; break; fi ;;
      esac
    done
  else
    saved_tty=$(stty -g <&3) || exit 1
    trap 'stty "$saved_tty" <&3' EXIT
    trap 'exit 129' HUP
    trap 'exit 130' INT
    trap 'exit 143' TERM
    stty -icanon -echo isig min 1 time 0 <&3 || exit 1
    esc=$(printf '\033')
    tab=$(printf '\t')
    eof=$(printf '\004')
    carriage_return=$(printf '\r')
    newline='
'
    # Preserve an Enter byte through command substitution.
    read_key() {
      key=$(dd bs=1 count=1 <&3 2>/dev/null && printf '.') || exit 1
      key=${key%.}
    }

    printf '%s\n  ↑/↓ or Tab/Shift+Tab to move\n' "$title" >&3
    if [ "$yes_no" = yes ]; then
      printf '  Enter, a number, or Y/N to select\n' >&3
    else
      printf '  Enter or a number to select\n' >&3
    fi
    draw_choices "$@"
    while :; do
      read_key
      if [ "$key" = "$esc" ]; then
        # A lone Escape cancels. Allow time for the rest of a terminal key sequence.
        stty min 0 time 2 <&3 || exit 1
        read_key
        case $key in
          '')
            printf 'Selection cancelled.\n' >&3
            exit 1 ;;
          '['|O)
            while :; do
              read_key
              case $key in [0-9]|';'|'?') continue ;; *) break ;; esac
            done
            case $key in A|Z) key=up ;; B) key=down ;; *) key=ignored ;; esac ;;
          *) key=ignored ;;
        esac
        stty min 1 time 0 <&3 || exit 1
      fi
      case $key in
        "$newline"|"$carriage_return") break ;;
        ''|"$eof") exit 1 ;;
        [1-9]) if [ "$key" -le "$count" ]; then selected=$key; break; fi ;;
        y|Y) if [ "$yes_no" = yes ]; then selected=1; break; fi ;;
        n|N) if [ "$yes_no" = yes ]; then selected=2; break; fi ;;
        up) selected=$(( (selected + count - 2) % count + 1 )) ;;
        down|"$tab") selected=$((selected % count + 1)) ;;
        *) continue ;;
      esac
      printf '\033[%sA\r\033[J' "$count" >&3
      draw_choices "$@"
    done
    printf '\033[%sA\r\033[J' "$((count + 3))" >&3
  fi
  shift "$((selected - 1))"
  choice=${1%% - *}
  printf '%s: %s\n' "$title" "$choice" >&3
  printf '%s\n' "$choice"
)

if [ "${1-}" = --select-z-choice ]; then
  shift
  [ "$#" -ge 2 ] && [ "$#" -le 10 ] || die 'a menu requires a title and one to nine choices'
  select_z_choice "$@"
  exit $?
fi

is_z_source_root() {
  [ -f "$1/CMakeLists.txt" ] && [ -d "$1/zu/src" ] && [ -d "$1/zfb/src" ]
}

find_source_root() {
  root_candidate=$(pwd -P) || return 1
  while :; do
    if is_z_source_root "$root_candidate"; then
      printf '%s\n' "$root_candidate"
      return 0
    fi
    [ "$root_candidate" != / ] || return 1
    root_candidate=${root_candidate%/*}
    root_candidate=${root_candidate:-/}
  done
}

find_system_git_manager() {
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
    if command -v "$candidate" >/dev/null 2>&1; then manager=$candidate; return 0; fi
  done
  return 1
}

install_system_git() {
  find_system_git_manager || die 'Install Git with your distribution package manager and rerun zinstall.sh.'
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
prompt_directory=yes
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
      --directory=*) destination=${arg#*=}; prompt_directory=no; continue ;;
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
    0) destination=$arg; prompt_directory=no; position=1 ;;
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
  if [ "$prompt_directory" = yes ]; then
    printf 'Checkout directory [%s]: ' "$destination" >&3
    if IFS= read -r edited <&3 && [ -n "$edited" ]; then
      destination=$edited
    fi
  fi
fi

if [ "$interactive" = yes ] && [ -z "$scope" ]; then
  scope=$(select_z_choice 'Dependency scope' local user system) || exit 1
fi
scope=${scope:-local}
case $scope in system|user|local) ;; *) invalid_arguments 'scope must be system, user, or local' ;; esac

# A relative path that starts with a dash must still be a directory operand.
case $destination in
  /*|./*|../*) clone_path=$destination ;;
  *) clone_path=./$destination ;;
esac
existing_checkout=no
if [ -e "$clone_path" ] || [ -L "$clone_path" ]; then
  [ ! -L "$clone_path" ] && is_z_source_root "$clone_path" && [ -e "$clone_path/.git" ] ||
    die "destination is not a Z checkout: $destination"
  existing_checkout=yes
fi
PATH="$HOME/.local/pkg/bin:$HOME/.local/.packages/bin:$HOME/.local/bin:$PATH"
if [ "$existing_checkout" = yes ]; then
  clone_path=$(CDPATH= cd "$clone_path" && pwd -P) || die "cannot enter $destination"
  PATH="$clone_path/deps/pkg/bin:$clone_path/deps/.packages/bin:$clone_path/deps/bin:$PATH"
fi
export PATH
local_git=no
if ! git --version >/dev/null 2>&1; then
  git_scope=$scope
  # Git is a standard package on the distributions recognized above.
  if [ "$interactive" = yes ] && [ "$scope" != system ] && find_system_git_manager; then
    git_scope=$(select_z_choice 'Install Git' "$scope - Keep $scope scope" \
      "system - Install with sudo $manager") || exit 1
  fi
  case $git_scope in
    system) install_system_git || die 'System-wide Git installation failed.' ;;
    user|local)
      prefix=$HOME/.local
      if [ "$git_scope" = local ]; then
        if [ "$existing_checkout" = no ]; then
          mkdir "$clone_path" || die "cannot claim new destination: $destination"
          local_git=yes
        fi
        prefix=$(CDPATH= cd "$clone_path" && pwd -P)/deps
      fi
      (
        bootstrap=$(mktemp "${TMPDIR:-/tmp}/z-user-packages.XXXXXXXX") || exit 1
        trap 'rm -f -- "$bootstrap"' EXIT
        curl -fsSL 'https://raw.githubusercontent.com/kaldron-labs/z/main/scripts/install-user-packages.sh' -o "$bootstrap" &&
          sh "$bootstrap" "$prefix" git
      ) || die "Git installation failed in $prefix."
      PATH="$prefix/pkg/bin:$prefix/.packages/bin:$prefix/bin:$PATH" ;;
  esac
  git --version >/dev/null 2>&1 || die 'Git is still unavailable after installation.'
fi

prepare_checkout() {
  if [ "$existing_checkout" = yes ]; then
    git_root=$(git -C "$clone_path" rev-parse --show-toplevel) &&
      [ "$git_root" = "$clone_path" ] || die "destination is not a Z checkout: $destination"
    printf 'Updating existing Z checkout in %s\n' "$destination"
    git -C "$clone_path" pull --ff-only --no-rebase || die "Git pull failed for $destination"
    return
  fi

  clone_target=$clone_path
  if [ "$local_git" = yes ]; then
    clone_target=$(mktemp -d "$clone_path/.checkout.XXXXXXXX") || die 'cannot stage the Git checkout'
    trap 'rm -rf -- "$clone_target"' EXIT
  else
    mkdir "$clone_path" || die "cannot claim new destination: $destination"
  fi
  git clone --depth "$depth" -- https://github.com/kaldron-labs/z "$clone_target" ||
    die "Git clone failed for $destination"
  if [ "$local_git" = yes ]; then
    find "$clone_target" -mindepth 1 -maxdepth 1 -exec mv -t "$clone_path" -- {} + ||
      die "cannot move the staged checkout into $destination"
    rmdir "$clone_target" || die 'cannot remove the empty checkout staging directory'
    trap - EXIT
  fi
}
if [ "$interactive" = yes ]; then
  prepare_checkout <&3
else
  prepare_checkout
fi
CDPATH= cd "$clone_path" || die "cannot enter $destination"
set -- --scope "$scope"
if [ -n "$compiler" ]; then set -- "$@" "--compiler=$compiler"; fi
if [ "$unattended" = yes ]; then set -- "$@" --non-interactive; fi
if [ "$interactive" = yes ]; then
  exec ./zconfig.sh "$@" <&3 3>&-
fi
exec ./zconfig.sh "$@"
