# Joining lists

[ZmList](../../../zm/src/ZmList.hh) transfers a source list's nodes in order
with constant-time `push` and `unshift`. The `+=` operator appends and
`-=` prepends. Both return the destination by reference. The source count becomes zero and
both endpoints become null. Self-joins leave the list unchanged.

A mutable iterator inserts after or before its current node without moving
the cursor. Before iteration starts, it appends or prepends. The iterator
already holds the destination lock, so callers should avoid simultaneous
joins in opposite directions on locked lists.

[ZmTest](../../../zm/test/ZmTest.cc) covers plain and derived lists, source
reuse, node identity, cursor behavior, and reverse traversal.
