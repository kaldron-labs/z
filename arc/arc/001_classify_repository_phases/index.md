# Classify repository phases

Reviewed the 60 phases in the repository archive and moved 13 to the
projects that own the work.

- The ingress-credit repair began in plain FIX receive handling and used the
  native TCP stack for verification. [FIX ingress credit](../../zfix/007_fix_ingress_credit/index.md)
- The I/O-buffer review centered on receive accounting in the user-mode TCP
  stack and propagated the pool API changes to its dependencies. [Zutcp I/O buffer review](../../zutcp/006_iobuf_repair_review/index.md)
- The TCP FIN question concerns the socket API used by Zi. [Zi TCP FIN](../../zi/026_check_sendmsg_tcp_fin_variant/index.md)
- The netmask and Mellanox sessions cover packet backend filtering and hardware
  plans. [AF_XDP netmask](../../zpkt/005_assess_netmask_necessity/index.md) · [Mellanox and hardware plans](../../zpkt/009_mellanox_upstream/index.md)
- The QUIC repair session records the coordinated fixes in QUIC, native UDP,
  and packet backends. [QUIC packet repairs](../../zquic/036_quic_packet_repairs/index.md)
- The libpq setup and GCC and Clang rebuilds are shared build work. [Build archive](../../build/index.md)

Inserted the relocated phases by date in their destination indexes. Kept the
existing phase numbers for the 47 entries still in the repository archive.
The scheduler diagnostics record does not identify a module, so it remains
in the [repository archive](../../repository/031_scheduler_diagnostics/index.md).
