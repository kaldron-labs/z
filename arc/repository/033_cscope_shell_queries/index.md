# cscope shell queries


## Sessions

- [2026-11-16 20-52-03](../../../transcripts/rollout-2026-11-16T20-52-03-01a1e621-983f-7452-85b1-a0a291489499.jsonl) — ```bash nvim -c 'Cs find t Params' ``` `-c` runs the Ex command after Neovim loads. Run it from the same project directory so your cscope database is found. `f` doesn’t map to `-x` or `-4`. Your earlier command used `t`: | Neovim query | Meaning | cscope | GNU Global | |---|---|---|---| | `find t Params` | Find text | `cscope -dL -4 'Params'` | `global -g -x 'Params'` | | `find f Params` | Find filenames | `cscope -dL -7 'Params'` | `global -P 'Params'` | Global’s `-x` only…
