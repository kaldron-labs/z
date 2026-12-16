## What this proposes

Zdf would let applications write and read changing text labels in standalone series and dataframe columns. Each series would keep a persistent dictionary of distinct nonempty labels and compress their stable integer codes with the existing integer codec. Empty text would mean null. The entire dictionary would stay in memory while open, and reaching either configured limit would prevent new labels even after old observations were purged.

## How the existing system works, per this document

Zdf accepts strings as frame identifiers and constants but rejects them as varying series, so applications currently have to manage their own label mappings. Its integer series already support compressed blocks, positional insertion, lazy payload loading and prefix purge. Dataframes combine columns for reads and deliver historical and live rows to subscribers. Zdf submits storage changes to Zdb, which handles persistence, replication and recovery.

## Findings

### Major — Feature, lines 30–34, 55–59, 278–281 and Detailed, lines 499–502

The problem statement says keeping every label ever seen defeats retention. The chosen design keeps every accepted label and eventually rejects new ones. The implementation test makes that tradeoff clear, but the goal could still be read as requiring continued acceptance of fresh labels as the retained window moves. State in the goal that the bound comes from a lifetime admission limit and that purge never restores capacity.

### Major — Feature, lines 92, 235–243, 276–278 and Detailed, lines 491–498

The late-trade journey says the follower uses existing replay rules. The plan mentions a rewind but never explains which rows an active or paused subscriber receives again, where replay resumes, or how the consumer recognizes the transition back to live delivery. The positional insertion link gives an implementation entry point, but the journey needs an observable outcome to make the proposed follower test understandable.

### Major — Feature, lines 160, 208–213, 274–275 and Detailed, lines 425–431

The persisted field is described as UTF-8, while the writer accepts a byte span and promises to preserve nonempty input byte for byte. The plan does not say whether valid UTF-8 is a caller prerequisite, whether the writer validates it, or whether arbitrary bytes are accepted. That leaves the admission contract unclear for malformed input, especially given the exclusion of binary series.

### Major — Feature, lines 271–279 and Detailed, lines 420–424, 440–442, 551–554

Bulk views are guaranteed while the caller retains a series or frame. The stop instructions also mention releasing entries after pending work drains, while the implementation ties release to the last owner. A reader cannot tell whether a retained bulk view remains valid after writer stop or store shutdown. Name the relevant stop operation and state which event ends the view’s lifetime.

### Nit — Feature, lines 38–42, 79, 184–185, 254–263 and Detailed, lines 472–475

The plan uses “native,” “runtime,” and “key-only reopen” before explaining how a caller selects those paths. Later references to native fields, runtime tuples and schema reconstruction give clues. A short explanation of what the caller supplies in each case would make the scope of the round-trip goal easier to follow.

### Nit — Detailed, lines 356–359, 540–554

The workflow assumes an existing `build/clang-debug` tree and installed storage consumer checks. The command block covers the Zdf and Parquet builds and tests, but it does not show how to prepare the build tree or invoke the CMake and pkg-config consumer checks. Link the relevant setup and consumer procedures so a new contributor can complete the final handoff.
