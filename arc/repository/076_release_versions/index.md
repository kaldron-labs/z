# PR version impact and local releases

Each PR declares its version impact and module on the first line of its
description, for example `(patch) [zi] correct use of ZmFn in ZiMultiplex`.
The required PR check validates that line. The release workflow batches PRs
through `main` and preserves their declarations in merge order under
`releases/<version>/CHANGELOG.md`.

The maintainer runs the top-level unit tests, builds a native package locally,
and uploads it to the draft for the version commit. GitHub handles batch
selection, version management and draft recovery. One platform's package set
is enough to publish.

[Implementation plan](plan.md) · [Local release instructions](../../../packaging/README.md#publish-a-locally-built-release)
· [Original EGM research](concepts_brief.md) · [Implementation and rehearsal](implementation.md)

## What other projects do

| Project | How it records and applies changes |
| --- | --- |
| Cloudflare Workers SDK | Contributors record package-level impact in changeset files. A push to `main` updates a version PR or publishes the versioned packages. Changesets combines all pending impacts for a package into one bump at the highest level. Three patch entries produce one patch increment. [Workers SDK workflow](https://github.com/cloudflare/workers-sdk/blob/76cde5665573d0089801c0bc734e18d5688ff847/.github/workflows/changesets.yml) · [Changesets aggregation rule](https://changesets.dev/guide/technical-decisions) |
| PicPeak | Stable changes accumulate in a rolling release PR. At 18:00 UTC a scheduled job enables its merge once checks pass. A maintainer can also cut a release on demand. The project adopted this to combine a day's fixes into a single version and Docker build. [Daily stable workflow](https://github.com/PicPeak/picpeak/blob/3c9472e48eef7a71c31edd749f4a071308c84f5c/.github/workflows/release-stable-daily.yml) |
| curl | curl builds daily snapshots from Git and identifies the source archives by date. Numbered releases follow their own release procedure. Contributors and testers can identify a day's build while release numbering follows the project's compatibility and release decisions. [Daily snapshots](https://curl.se/snapshots/) · [Release procedure](https://curl.se/dev/release-procedure.html) |
