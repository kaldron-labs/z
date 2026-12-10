#!/bin/sh
set -eu

if test -n "${Z_AERON_SKIP-}"; then
  printf '1..0 # SKIP %s\n' "$Z_AERON_SKIP"
  exit 0
fi

sep=:
if test "${OS-}" = Windows_NT; then sep=';'; fi
peer() {
  "$Z_AERON_JAVA" --add-exports java.base/jdk.internal.misc=ALL-UNNAMED \
    -cp "$classes$sep$Z_AERON_JAR" QuotePeer "$@"
}

n=0
failures=0
printf '1..8\n'
for order in little big; do
  case "$order" in
    little) classes=$Z_AERON_LITTLE_CLASSES ;;
    big) classes=$Z_AERON_BIG_CLASSES ;;
  esac
  for fixture in quote book; do
    native="native-$order-$fixture.bin"
    aeron="aeron-$order-$fixture.bin"
    n=$((n + 1))
    if { "$Z_AERON_NATIVE" write "$order" "$fixture" "$native" &&
      peer read "$fixture" "$native"; } >"$native.log" 2>&1; then
      printf 'ok %d - native to Aeron %s %s\n' "$n" "$order" "$fixture"
    else
      printf 'not ok %d - native to Aeron %s %s\n' "$n" "$order" "$fixture"
      sed 's/^/# /' "$native.log"
      failures=1
    fi
    n=$((n + 1))
    if { peer write "$fixture" "$aeron" &&
      "$Z_AERON_NATIVE" read "$order" "$fixture" "$aeron" &&
      cmp "$aeron" "$native"; } >"$aeron.log" 2>&1; then
      printf 'ok %d - Aeron to native %s %s with identical bytes\n' "$n" "$order" "$fixture"
    else
      printf 'not ok %d - Aeron to native %s %s with identical bytes\n' "$n" "$order" "$fixture"
      sed 's/^/# /' "$aeron.log"
      failures=1
    fi
  done
done
exit "$failures"
