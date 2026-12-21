# FIX receive message fields

[FrameResult](../../../zfix/src/ZfixFrame.hh) carries the borrowed wire,
BeginString, MsgType and content spans directly. [RxMsg](../../../zfix/src/ZfixRxMsg.hh)
and [RawInput](../../../zfix/src/ZfixRaw.hh) inherit the result so dispatch,
session decoding and tracing can consume the retained message directly.
Standalone callers pass a completed result where they previously passed
its `view`. Managed callers use `msg.content` in place of `msg.frame.content`.

[RxFramer](../../../zfix/src/ZfixRxFramer.hh) rebases spans if extraction
can move a validated frame. Fragmented frames are parsed in their final
buffer. Live and indexed message handlers keep the content span and its
wire offset so a temporary framing result can expire before decoding.

[Framer tests](../../../zfix/test/ZfixRxFramerTest.cc) exercise coalesced
input and every binary split with an RxMsg as the framing destination.
