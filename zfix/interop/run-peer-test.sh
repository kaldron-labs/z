#!/bin/sh
set -eu

run_fixture() {
  case $Z_FIX_FIXTURE in
    codec)
      sh "$Z_FIX_SCRIPTS/codec-test.sh" "$Z_FIX_NATIVE_CODEC" "$Z_FIX_PEER_CODEC" "$Z_FIX_DICTIONARY" ;;
    dependency)
      "$Z_FIX_NODE" "$Z_FIX_SCRIPTS/dependency-test" "$Z_FIX_PEER_PROBE" "$Z_FIX_DICTIONARY" ;;
    duplicate)
      "$Z_FIX_NODE" "$Z_FIX_SCRIPTS/duplicate-test" --native-client "$Z_FIX_NATIVE_CLIENT" \
        --quickfix-client "$Z_FIX_PEER_CLIENT" --quickfix-server "$Z_FIX_PEER_SERVER" \
        --dictionary "$Z_FIX_DICTIONARY" ;;
    *)
      set -- --native-client "$Z_FIX_NATIVE_CLIENT" --native-server "$Z_FIX_NATIVE_SERVER" \
        --quickfix-client "$Z_FIX_PEER_CLIENT" --quickfix-server "$Z_FIX_PEER_SERVER"
      case $Z_FIX_FIXTURE in
        process) "$Z_FIX_NODE" "$Z_FIX_SCRIPTS/matrix" "$@" --profile canonical; return $? ;;
        fault) "$Z_FIX_NODE" "$Z_FIX_SCRIPTS/matrix" "$@" --profile faults; return $? ;;
        security|lifecycle|probe)
          "$Z_FIX_NODE" "$Z_FIX_SCRIPTS/$Z_FIX_FIXTURE-test" "$@" --dictionary "$Z_FIX_DICTIONARY"; return $? ;;
        *) printf 'Unknown FIX fixture: %s\n' "$Z_FIX_FIXTURE" >&2; return 1 ;;
      esac ;;
  esac
}

printf '1..1\n'
if run_fixture >fixture.log 2>&1; then
  printf 'ok 1 - FIX %s fixture\n' "$Z_FIX_FIXTURE"
else
  printf 'not ok 1 - FIX %s fixture\n' "$Z_FIX_FIXTURE"
  sed 's/^/# /' fixture.log
  exit 1
fi
