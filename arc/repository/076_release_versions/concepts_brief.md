# PR version impact and a nightly GCC release of Z

The original hosted package design is superseded by the [local release plan](plan.md).

**Author** Huw Rogers

**Date** 2026-12-08

## Overview

A release can fail after its version reaches `main`. Retrying works when a runner
fails. If a defect in the release commit prevents packaging, every retry of those
sources will fail. The proposed nightly process needs a way to handle both cases.

Z currently has one project version, `0.1.0`, and publishes no releases. Contributors
would declare the impact of each PR. Maintainers would publish one numbered GitHub
Release for a batch of merged PRs. Consumers would receive GCC Release builds of all
supported modules in Linux distribution packages and a Windows x64 SDK ZIP from the
same commit. [Phase 076 research and working hypothesis](index.md)

## Analysis

| Design question | What reviewers found | Proposal for the design |
| --- | --- | --- |
| Which declaration determines the version? | Maintainers may correct a PR's impact, module or summary after merge. | After tests pass, read each PR's current first line once and apply the PR validation rule. Use those lines for both the bump and the changelog. The release commit records the accepted lines, and publication retries read that commit. |
| What test result permits a release? | The repository's top-level `make test` runs the configured modules' unit suites and stops on failure. | Run it from the repository root for the all-module GCC Release build. Every test must pass before the version bump. [Build guide](../../../docs/build.md#build-system) |
| Which assets make the release complete? | Two builds using the Debian recipe can produce identically named downloads. The Windows guide demonstrates an HTTP-only SDK and requires clean-host qualification before publication. | Publish all eight package builds in the [release matrix](index.md#release-build-matrix). Build all supported modules and label Linux downloads by distro, release or snapshot date, and architecture. Qualify the Windows ZIP and checksum on a clean host. [Linux recipes](../../../packaging/README.md) · [Windows SDK](../../../packaging/windows/README.md) |
| How does a maintainer resume or replace an unpublished version? | A runner failure can be retried at the same commit. A source defect needs a fix on `main`. | Resume the release commit using verified assets from its draft GitHub Release. An owner may abandon the candidate and rebuild the full batch with a fix. [Release recovery](index.md#release-recovery) |

## Goals vs. Non-Goals

- **Contributor contract.** Start the PR description with an impact, a space, a
  bracketed area, a space and a short summary. For example,
  `(patch) [zi] correct use of ZmFn in ZiMultiplex`. Use `[repository]` for a
  repository-wide change. Reject a missing or invalid declaration and identify the
  field to fix. The remainder of the body can list other touched modules, tests and
  platform details. [Original proposal](https://github.com/kaldron-labs/z/blob/96464f1dfc144f06eda661767943bca2e0bdd463/TODO.md#L3-L11) · [PR guidance](../../../docs/build.md#commit--pull-request-guidelines)
- **One version for the release.** `patch` increments the patch number. `minor`
  increments minor and resets patch. `major` increments major and resets minor and
  patch. The area identifies the change for readers. Linux library filenames and
  pkg-config requirements carry the full version. [Library metadata](../../../cmake/ZTargets.cmake)
- **Scope limits.** Per-module versions, scheduled publication with no merged PRs, and running
  integration or interoperability suites in the nightly unit gate lie outside the
  working hypothesis. PRs retain the static `zverify` audit. [Nightly proposal](index.md#proposed-nightly-release)

## Alternatives Weighed

| Alternative | Trade-off for Z |
| --- | --- |
| Commit a version change with every PR, as in the original TODO | Gives each merge a version immediately. Several PRs then change the same version file before the next package set exists. The nightly proposal applies one bump to the set consumers receive. |
| Keep changeset files or a rolling release PR | Persistent entries or a reviewable release PR can preserve the pending changes. A second contributor declaration would duplicate the PR body, and a rolling PR would need its own checks and merge rules. |
| Use dated nightly snapshots | Makes each day’s build identifiable. Numbered package versions and the compatibility impact still need a separate decision. |

The [comparisons with Changesets, PicPeak and curl](index.md#what-other-projects-do)
describe precedents.

## Key Decisions & Staging for Next Steps

The working hypothesis has the following sequence.

**Owner request added after review.** An owner can request the same release
from `main` at any time using `workflow_dispatch`. Check the requester’s
owner authorization before granting access to the release writer. Both
triggers share the unit-test gate, version calculation, artifact set and
publication state. A manual request proceeds even with zero merged PRs, including
when all changes came from direct pushes. [GitHub manual workflow runs](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/manually-run-a-workflow)

1. At activation, save the current `main` SHA and starting version **once**. The
   recorded `96464f1d` was the observed tip during research. On a given night,
   select a commit on `main` and take the PRs after the saved boundary that are
   included in that commit. An empty scheduled run leaves the boundary and version in place
   and skips testing. A missed night leaves its PRs eligible.
2. Configure a GCC Release build of all supported modules on Ubuntu 26.04 LTS
   x86-64 at the selected commit. Run `make test` from the repository root.
   When it completes with all tests passing, validate the current PR lines.
   If any declaration is missing or invalid,
   identify the PR and stop so a maintainer can correct it and rerun. Otherwise,
   apply the highest declared PR impact once to the last released version (the
   saved starting version for the first release). Two patches and a minor move
   `0.1.0` to `0.2.0`. For a manual release with zero merged PRs, increment
   the patch number once, taking `0.1.0` to `0.1.1` in this example.
3. Commit `VERSION` and `releases/<version>/CHANGELOG.md` together on top of the
   tested commit with the message `release <version>`. The changelog lists the
   validated PR lines verbatim as bullets in merge order. For a manual release
   with zero PRs, it records that the owner triggered the release with no merged
   PRs since the previous release. [Changelog example](index.md#proposed-nightly-release)
   If `main` advances before the push, retest the updated batch once. A second
   advance defers the release to the next nightly or owner-triggered run.
   Reconfigure every packager from the resulting version commit. When all eight
   targets pass package qualification, tag that commit and publish its changelog
   as the GitHub Release notes.
4. On retry, identify the pending release by its commit on `main`. Reuse or
   create its draft, verify staged assets, and check for successful publication
   after a lost response. If an owner replaces a defective candidate, include
   the original PRs and subsequent merges, calculate the bump from the last
   published version, and rebuild all eight targets from the new tested revision.
   [Release recovery](index.md#release-recovery)

A dedicated GitHub App installed only on `kaldron-labs/z` supplies short-lived
write credentials for the version commit, draft assets, tag, and publication.
Provision contents write access and direct-push bypass on `main` before
activation. Test and package jobs use read access.
[Release permissions](index.md#release-permissions)

Enable validation for open and new PRs before saving the activation SHA.
Document how contributors choose an area for mixed changes and an impact while
the project version is below 1.0.

**Package qualification.** Each target must produce the expected modules and
artifacts for its version and architecture. Install the SDK in a clean target
environment and build and run a consumer through both CMake and pkg-config.
Keep the release in draft until all eight targets pass. Retries may reuse a
passing result for the same release commit and matching asset digests.
[Platform checks](index.md#package-qualification)

During implementation, rehearse the full matrix and exercise a partial upload,
a lost publication response, new merges during a retry, and replacement of a
candidate that needs a source fix.

**Review coverage.** All seven independent brainstorm reviews completed. Design
examined build cost and contention, codebase details examined release diagnostics,
zoom-out examined reuse, comprehension examined contributor and consumer guidance,
implementation readiness examined rollout and recovery, structural examined
long-term maintenance, and inventive catalyst examined merge-time capture and
staged publication. Implementation and release qualification are future work.
