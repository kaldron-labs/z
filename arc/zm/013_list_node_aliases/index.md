# list node aliases


## Sessions

- [2026-12-01 16-22-22](../../../transcripts/rollout-2026-12-01T16-22-22-01a2326a-15c1-7d42-9f1e-16264d407dba.jsonl) — Yes, for production code in this repo. The only reference I found is a compile-time assertion that `ZList_Node` and `ZList::Node` are the same type. ZmTest.cc All three macro forms derive from `ZmList`, which defines its public `Node` type directly through `ZmList_NodeT`. The generated `Name_Node` alias is redundant. Removing the aliases and the assertion would leave the node type and runtime behavior intact. Any downstream code that spells `Name_Node` would need to use `Name::Node`. ZmList.hh · Macro definitions
