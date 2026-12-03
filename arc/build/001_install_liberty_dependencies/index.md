# install liberty dependencies


## Sessions

- [2026-10-17 13-48-49](../../../transcripts/rollout-2026-10-17T13-48-49-01a14a1f-5539-7d22-8702-abd47b5b1200.jsonl) — Install -liberty dependencies. `-liberty` requires `libiberty-dev`. Installation was blocked: this session disables `sudo`, and the local-install fallback failed because the Ubuntu package server’s DNS lookup failed. Run in a terminal with sudo access: ```bash sudo apt-get install libiberty-dev ``` Installed `libiberty-dev` system-wide. Verified that a C++ program links with `-liberty` and runs successfully.
