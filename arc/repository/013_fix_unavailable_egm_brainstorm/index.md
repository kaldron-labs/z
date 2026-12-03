# fix unavailable egm brainstorm


## Sessions

- [2026-11-08 11-35-12](../../../transcripts/rollout-2026-11-08T11-35-12-01a1baf0-e8d8-78c1-a017-2d07306ac9c1.jsonl) — Fix unavailable /egm-brainstorm. EGM is installed and loaded: this session lists `egm:egm-brainstorm` among its available skills. The issue is invocation syntax. In Codex, select EGM Brainstorm from the skill picker, or type `$egm-brainstorm` and select the matching completion. For example: ```text $egm-brainstorm Add webhook delivery to this project. ``` Codex uses `$` for explicit skill invocation. Official OpenAI documentation The installed EGM README also explicitly says to use Codex’s skill picker; its `/egm-brainstorm` examples apply to other hosts. No reinstall is needed.
