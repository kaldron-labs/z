# 1 - Re-organize `arc`

re-organize all the material in `arc` by Z module, e.g. `zhttp`

this will result in, for example: `arc/zhttp/000_cleanup/renaming.md`:
- `zhttp` is the module
- `000` is numbered from 000 upwards with time
- `cleanup` is a summary of the work performed in that iteration, using snake-case
- the `renaming.md` file is an existing file in `arc`, renamed to align with the contents, using snake-case

# 2 - Complete `transcripts`

copy all the local codex transcripts relating to `~/src/z` work previously performed on this system into `transcripts`
- do not overwrite existing transcripts from other hosts

at completion of this phase, `transcripts` should contain a complete record of work performed in `~/src/z` by codex

# 3 - Fill gaps in `arc` from transcripts

review all the transcripts in `transcripts`:
  1. identify matching work or artifacts documented in `arc`
  2. add missing artifacts in `arc`, aligning with the above organization of `arc`
  3. for each transcript, summarize the work performed in an `index.md` file, e.g. `arc/zhttp/000_cleanup/index.md`, with references to the other artifacts in that directory

# 4 - Index the completed `arc`

create `index.md` files at top-level in `arc/index.md`, and within each project folder, e.g. `arc/zhttp/index.md`; index files should already exist in the individual work phases/iteration directories following phase 3 above
