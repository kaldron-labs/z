# assess netmask necessity


## Sessions

- [2026-11-22 11-32-00](../../../transcripts/rollout-2026-11-22T11-32-00-01a20307-00fa-7e63-89aa-9c27ed7d34e2.jsonl) — Assess netmask necessity. Only if you want selective traffic ownership. It’s a destination CIDR filter, rather than interface subnet configuration. - Set: matching IP packets go to AF_XDP; other traffic passes to the kernel. Removed `netmask` and the unused CIDR parser, filter state, and BPF branch builder. Updated callers, tests, and docs. XDP now redirects all interface traffic. Verified Zxdp and Zutcp unit suites, kernel redirect and raw packet tests, and affected caller builds.
