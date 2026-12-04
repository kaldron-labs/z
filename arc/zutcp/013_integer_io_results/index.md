# Integer I/O results

The [packet status migration](../../zpkt/012_integer_io_results/index.md)
also applies to `MxPlugin::txReady`, `MxPlugin::submitPacket`, and
`Cxn::resumeTx`. The native TCP and UDP paths and test fixtures use `int`
for the status and continue to use the shared I/O constants.
