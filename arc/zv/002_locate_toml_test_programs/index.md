# locate toml test programs


## Sessions

- [2026-11-22 11-24-33](../../../transcripts/rollout-2026-11-22T11-24-33-01a20300-304c-7110-899f-8be455800343.jsonl) — Locate TOML test programs. The TOML tests are in `zv`: - zv/test/ZvTOMLTest.cc — main C++ test program; built executable is `zv/test/ZvTOMLTest`. - zv/test/toml-test/ — valid and invalid TOML fixtures. - zv/interop/zvtomlinteroptest.sh and zvtomlinterop.py — interoperability tests. Choose TOML when you want a configuration file with fewer interpretation rules. Choose YAML when its richer document structure is useful.
