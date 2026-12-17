**What this proposes**

Zdf would store text and arbitrary bytes directly in length-prefixed blocks. Standalone callers could enable compression at creation and would have to request the same setting on every open. Compressed series would return owned values even when a block stays raw. Dataframes would use dictionary symbols for keyed strings and uncompressed direct storage for other strings and all bytes.

**How the existing system works, per this document**

Zdf assigns dictionary codes to nonempty strings and keeps each open series’ dictionary in memory. Distinct strings can exhaust dictionary budgets and prevent tuple appends. Zdf currently lacks a series for arbitrary binary data. A dataframe can derive its name from one non-series primary-key string and restore other constants from catalog JSON.

- **C1 · Major — Standalone series and step 2, lines 171–179, 614–617, 673–679.** Both compression modes use the same handle type. The plan says callers explicitly select owning reads but gives no signature or example showing how `seek`, `follow` or `read` selects ownership, or how callers observe rejection of a borrowed read. This leaves the public contract unclear.
- **C2 · Major — Offline insertion and step 2, lines 436–440, 688–694, 803.** The plan never explains how a later series acquires an implicit null prefix or which offsets remain implicit after insertion. A reader cannot derive `G` from the insertion rank and original series start, or tell why a prefix might need more than the three outputs reserved for a splice. A worked example would clarify both cases.
- **C3 · Nit — Frame reads and writes, lines 214–221, 465–467, 751–759.** “Stored codec” could mean the dataframe representation or the block’s compression plugin. Name `DataFrame::Codec` here because direct dataframe blocks always have an empty compression name.
- **C4 · Nit — Step 2, lines 680–690.** “In the same file” follows a reference to `ZdfSeriesTest.cc`, although the edit appears intended for `ZdfSeries.hh`. Name the implementation file explicitly.

Read the comprehension instructions and the complete plan, including feature lines 1–573 and detailed lines 574–899. No other documents, builds or edits.
