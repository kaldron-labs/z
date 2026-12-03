# Zdb outgoing table buffer allocation

The multiplexer overload of tableBufAllocFn<T>() requests an App allocator for outgoing table buffers. ZiMultiplex routes TxTCP requests to an installed transport plugin. Requesting App bypasses that path. The allocation callback also writes the envelope offset to buf->skip immediately after allocBuf(). A finite provider can return an empty reference on exhaustion, so that write can dereference null. [Zdb allocation callback](../../../zdb/src/ZdbBuf.hh#L178) · [ZiMultiplex dispatch](../../../zi/src/ZiMultiplex.hh#L1024)

Change the outgoing allocator role to TxTCP and preserve the table’s requested size, alignment, heap and count. In the callback, use `if (!buf) return buf;` before assigning skip. This propagates exhaustion to the caller and keeps both returns typed as ZmRef<IOBuf>. A bare `return nullptr;` would conflict with the lambda’s deduced return type. The standalone allocator and receive/reassembly paths serve separate uses.

Verify the change in ZdbFBTest with a finite plugin-backed pool. Check that the plugin receives the TxTCP role and requested geometry, a successful allocation reserves the envelope, exhaustion returns an empty reference, and allocation succeeds after a buffer is returned. Cover standalone allocation separately. This test can use a local ZiMxPlugin fixture without a DPDK installation.
