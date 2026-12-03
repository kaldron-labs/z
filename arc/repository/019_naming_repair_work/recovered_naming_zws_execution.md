# Zws naming execution

All destinations were searched before edits across Zws C++ roles. No declaration
collisions; only comments contain ordinary English `opening`. Token edits
preserve those comments, wire literals, diagnostics and external contracts.

| Original | Disposition / owning contract |
| --- | --- |
| `allocatedBuf_` | Applied `allocatedBuf` with the HTTP owner: TxLayer's lower-writer SFINAE queries and fixture providers now agree with HTTP's allocation-authority API. |
| `appendOwned_` | Applied `appendOwned`: TxLayer transfers final-writer allocation ownership; no wrapper API. Both unit fixture families updated. |
| `armClose_` | Applied `armClose`: Codec schedules the close deadline timer; standalone timer action. |
| `armPing_` | Applied `armPing`: Codec schedules the idle ping timer; standalone timer action. |
| `armPong_` | Applied `armPong`: Codec schedules the response deadline timer; standalone timer action. |
| `connectCase_` | Applied `connectCase`: Autobahn app constructs the case URL and invokes its connection action; no wrapper. |
| `emitEmpty_` | Applied `emitEmpty`: TxLayer allocates/prepares an empty final frame when flush emitted no payload; no wrapper. |
| `endTCP_` | Applied `endTCP` with HTTP owner: TCPOwnedLink fixture implements the TCPStream callback contract. |
| `errorClose_` | Applied `errorClose`: Codec emits an appropriate protocol close after an error; a synchronous action called by notifyError. |
| `failHandshake_` | Applied `failHandshake`: LinkState guards first handshake error notification; no wrapper. |
| `notifyError_` | Applied `notifyError`: Codec clears buffered state, emits close if appropriate and reports error; no wrapper. |
| `opening_` | Applied `opening`: Codec arms handshake deadline; LinkState open_ and protocol test invoke it as part of larger lifecycle work. |
| `partTCP_` | Applied `partTCP` with HTTP owner: TCPOwnedLink fixture receives retained TCP entries. |
| `prepareAppend_` | No current owning declaration: TxLayer now delegates buffer geometry/flush to ZiTxLayer and overrides its single prepareBuf_ callback. Former append preparation path is absent from this implementation. |
| `prepareBuf_` | Retained inherited CRTP hook required by excluded ZiTxLayer in zi/src/ZiTxStream.hh. TxLayer uses it for frame preparation and empty emission. |
| `prepareRange_` | No current owning declaration: range preparation is replaced by the ZiTxLayer buffer callback and TxLayer::prepare_ frame preparation path. |
| `sendControl_` | Outside this plan's 21-row queue; preserved. |
| `transmitFailed_` | Applied `transmitFailed`: Codec transmit-failure event invoked from output callbacks and direct sends; independent from receive/timer failure event order. |

Phase 7 build/test verification pending. The queue has 17 rows in the table above
plus no additional rows; the authoritative plan's exact row coverage is audited
at completion.
