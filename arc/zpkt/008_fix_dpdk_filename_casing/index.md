# fix dpdk filename casing


## Sessions

- **2026-11-27 11:13:57** — Fix DPDK filename casing. Renamed `ZpktDPDK.cc` to `ZpktDpdkPlugin.cc`. It exports the `ZpktPlugin` factory, reads backend configuration, and creates network interfaces. `ZpktDpdk.cc` implements DPDK EAL initialization, cleanup, and port claims. The plugin owns an `EAL` instance. Renamed the three `ZpktXDP...` files to `ZpktXdp...` and updated the include guards, build references, and documentation links. Committed as `f25a2b015` and pushed to `origin/main`. Both XDP modules built successfully, and all 31 Zpkt unit tests passed.
