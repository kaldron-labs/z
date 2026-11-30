# The per-user package environment can be shared with other projects.
z_user_prefix=${MAMBA_ROOT_PREFIX:-$HOME/.local/share/mamba}
z_local_prefix=$HOME/.local

use_user_dependencies() {
  case ":$PATH:" in
    *":$z_local_prefix/bin:"*) ;;
    *) PATH="$z_local_prefix/bin:$PATH" ;;
  esac
  if [ -d "$z_user_prefix/conda-meta" ]; then
    case ":$PATH:" in
      *":$z_user_prefix/bin:"*) ;;
      *) PATH="$z_user_prefix/bin:$PATH" ;;
    esac
  fi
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
