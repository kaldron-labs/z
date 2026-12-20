**What this proposes**

`zdf_arrow` will let applications share Arrow batches in memory, stream successive batches and read individual batches from files. It will preserve values, nulls and dictionary meanings while allowing consumers to retain batches independently of the producer. A separate `zdf_arrow` adapter will carry a single Zdf subscription from historical replay into live delivery, pausing for slow consumers and reporting gaps or repeated rows.

**How the existing system works, per this document**

Zdf reads selected series into caller-provided storage and returns borrowed text views backed by separate dictionaries for each string series. Zdf uses empty text to represent null, while Arrow distinguishes the two. A Zdf subscription can replay history and continue with live rows, but late insertions can rewind it and retention can remove unread rows.

- **Major — Non-Goals and Live follow, lines 92–98, 108–112 and 148–155.** The adapter belongs to a separate project, yet the draft directs the reader to test it without saying when or where. Clarify which live behaviors must be demonstrated by `zdf_arrow` alone and which tests belong to the future adapter project. This affects what readers understand to be required for the initial release.
- **Nit — Live follow, lines 118–119 and 134–138.** The draft never explains what a “dataframe shard” is or why the consumer posts work back to it. A short definition identifying where subscription callbacks run and who can operate the follower would connect those steps.
- **Nit — Live follow, lines 127–133.** “Adapter control” is introduced without a definition. Explain how a caller receives the replay-complete signal, particularly whether an IPC reader can observe it or only the application running the adapter can.
