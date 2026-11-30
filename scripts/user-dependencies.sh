# The scope prefixes are searched on every invocation, regardless of install scope.
z_user_prefix=$HOME/.local
z_local_prefix=$source_root/deps

use_user_dependencies() {
  for z_prefix in "$z_user_prefix" "$z_local_prefix"; do
    for z_bin in "$z_prefix/bin" "$z_prefix/.packages/bin" "$z_prefix/pkg/bin"; do
      [ -d "$z_bin" ] || continue
      case ":$PATH:" in
        *":$z_bin:"*) ;;
        *) PATH="$z_bin:$PATH" ;;
      esac
    done
  done
  z_pnpm_home=${PNPM_HOME:-${XDG_DATA_HOME:-$HOME/.local/share}/pnpm}
  for z_bin in "$z_pnpm_home" "$z_pnpm_home/bin" \
      "$z_local_prefix/npm/node_modules/.bin" "$z_local_prefix/pnpm/node_modules/.bin"; do
    [ -d "$z_bin" ] || continue
    case ":$PATH:" in
      *":$z_bin:"*) ;;
      *) PATH="$z_bin:$PATH" ;;
    esac
  done
  export PATH
  for z_prefix in "$z_local_prefix" "$z_user_prefix"; do
    [ -d "$z_prefix" ] || continue
    case ":${CMAKE_PREFIX_PATH-}:" in
      *":$z_prefix:"*) ;;
      *) CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:+$CMAKE_PREFIX_PATH:}$z_prefix" ;;
    esac
  done
  if [ -n "${CMAKE_PREFIX_PATH-}" ]; then export CMAKE_PREFIX_PATH; fi
}

use_scope_python() {
  z_python=
  command -v python3 >/dev/null 2>&1 || return 0
  z_python=$(python3 -I "$source_root/scripts/setup-python-packages.py" --select --scope "$1") ||
    return 1
  if [ -n "$z_python" ]; then export PATH="${z_python%/*}:$PATH"; fi
}

use_scope_pkg_config() {
  pkg_config=${PKG_CONFIG:-pkg-config}
  z_pkg_config_env=${PKG_CONFIG-}
  if [ -z "$z_pkg_config_env" ] && ! pkg-config --version >/dev/null 2>&1; then
    if command -v pkgconf >/dev/null 2>&1; then
      pkg_config=pkgconf
      z_pkg_config_env=\"$(command -v pkgconf)\"
    fi
  fi
}
