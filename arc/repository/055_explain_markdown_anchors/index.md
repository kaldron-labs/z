# explain markdown anchors


## Sessions

- [2026-11-30 01-13-20](../../../transcripts/rollout-2026-11-30T01-13-20-01a22a03-7a7c-7600-abda-472ec2c7adc3.jsonl) — Explain Markdown anchors. Use a Markdown link with `#` followed by the heading’s anchor. ```markdown Jump to XYZ XYZ ``` On GitHub, heading anchors are lowercase and spaces become hyphens, so `## Build and Test` becomes `#build-and-test`. To jump to a spot without a heading, add an HTML anchor if your Markdown renderer supports it. ```markdown Jump to XYZ <a name="xyz"></a> Text at the destination. ```
