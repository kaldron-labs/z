# Database saga example

## Overview

In-memory two-shard account transfer using a four-phase saga.

## Interface

- Non-installed `zdbsaga` takes no arguments and transfers 125 between accounts initially holding 1000 and 250. [CMakeLists.txt:zdbsaga] [zdbsaga.cc:main] [zdbsaga.cc:run]
- `BalanceTransfer` inserts a pending transfer, debits, credits, then marks completion; the first three phases define compensation. [zdbsaga_tables.cc:BalanceTransfer::phases]

## Invariants

- Moved phase completions retain the definition and raw saga pointer across shard work; invoke completion after commit as the final use in the callback. [zdbsaga_tables.cc:BalanceTransfer::phases]
- Shard selection is `(id - 1) & 1`; IDs are keys, balances/status are mutable. [zdbsaga_tables.cc:accountShard] [zdbsaga_tables.cc:Account] [zdbsaga_tables.cc:Transfer]
- Activation and completion are awaited before database stop, multiplexer stop, and database finalization. [zdbsaga.cc:run]

## Side Effects

- Starts six configured threads, mutates an in-memory store, prints final balances, and logs to stderr. [zdbsaga.cc:config] [zdbsaga.cc:run] [zdbsaga.cc:main]

## Verification

With Zdb examples enabled in the Clang Debug build, run
`cmake --build build/clang-debug --target zdbsaga` and
`build/clang-debug/bin/zdbsaga`. The process checks for Complete status and
balances of 875 and 375 before returning zero.
[zdbsaga_tables.cc:transferComplete] [zdbsaga.cc:run]
