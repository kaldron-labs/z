# Forward ZuTest's TAP at a nested indentation without replaying the peer
# through another runner. Check the peer stream as well as its process status
# so a failing assertion cannot become a passing parent assertion.
zutcp_forward_tap() {
  awk -v prefix="$1" '
    { sub(/\r$/, "") }
    /^TAP version [0-9]+$/ { next }
    /^1\.\.[0-9]+$/ {
      if (planned++) failed = 1
      expected = substr($0, 4) + 0
    }
    /^(ok|not ok)([ \t]|$)/ {
      ++count
      number = ($1 == "ok" ? $2 : $3)
      if (number != count) failed = 1
    }
    /^[ \t]*not ok([ \t]|$)/ && !/[#][ \t]*TODO([ \t]|$)/ { failed = 1 }
    /^[ \t]*Bail out!/ { failed = 1 }
    { print prefix $0; fflush() }
    END { if (failed || planned != 1 || expected != count || !count) exit 1 }
  '
}
