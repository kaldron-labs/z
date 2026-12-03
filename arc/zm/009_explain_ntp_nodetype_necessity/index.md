# explain ntp nodetype necessity


## Sessions

- **2026-11-03 09:11:50** — Explain NTP NodeType necessity. `NodeType` preserves the ability to use an existing concrete intrusive node after removing the positional `Node_` template parameter. Removed `NodeType` and `ZmListNodeType`. HTTP and gRPC callers now derive from generated list nodes, preserving ownership without extra allocations. Verified: `ZmTest`, all 44 gRPC tests, and 45 focused HTTP tests pass. Builds are warning-free.
