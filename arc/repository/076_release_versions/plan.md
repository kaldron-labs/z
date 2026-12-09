# Implement PR version impact and nightly Z releases

Deliver a required PR description check and a release workflow for `main`.
GitHub handles version management and draft creation. The maintainer runs
the unit tests, builds the native package, and publishes it from a local machine. See the [phase index](index.md) for
release policy and the [concepts brief](concepts_brief.md) for the original design.

## 1. Ship the PR check

Add a read-only Linux job to the existing PR workflow. Give it its own required
check name so a contributor can tell a malformed description from a static
audit failure. Use the existing PR event list, including `edited`. Keep
`zverify` on its single Linux runner. The maintainer runs release unit tests locally. [Existing PR workflow](../../../.github/workflows/zverify.yml)

Put the first-line parser in an extensionless Node.js module under `packaging/`
and share it with the release job. Read the PR body as data. Require a first
line of the form `(patch) [zi] fix ZmFn use in ZiMultiplex`, accepting
`patch`, `minor`, or `major`, a space, a nonempty bracketed module, a space,
and a nonblank summary. Accept `[repository]` for repo-wide work. Preserve
the accepted line, including its original spelling. Report the field to fix.
Document the format and one mixed-module example in the PR guidance.
[Contributor guide](../../../docs/build.md) · [Node.js conventions](../../../docs/node.md)

**Acceptance.** Exercise valid declarations, CRLF, missing fields, an empty
body, and a declaration on the second line. Correcting a body on an open PR
must rerun the check. Enable the required check before recording the initial
release boundary.

## 2. Select the batch and test locally

Keep the nightly batch check and owner dispatch from `main`. Serialize
workflow runs. Require an active organization owner for dispatch and for
reruns, using the existing read-only membership credential.

Fetch `main` and find the last published release or the configured first
release boundary. Resolve merged PRs included in the tip, in merge order.
Deduplicate them by number. An empty nightly check exits. A nonempty
nightly check reports the commit SHA. A manual release can proceed with
an empty batch.

The owner tests that SHA locally using GCC Release with all configured
modules. Require every top-level `make test` suite to pass. Use the local
[vetted test wrapper](../../../packaging/release-linux), which runs the
existing strict TAP and CTest checks. Supply the tested SHA when dispatching
**Z release**. The workflow compares the owner's attestation with current
`main` before obtaining the App write token. If `main` advances before the
atomic push, require the owner to test the new tip.

**Acceptance.** An empty nightly check writes nothing. A missing or stale
tested SHA prevents a fresh version write. A pending candidate can be
recovered without a second test. The runner executes no compilation.

## 3. Commit the version and create a draft

After the owner supplies the tested SHA, read the current accepted first line
of each merged PR. Apply the highest impact once to the last published
version. An empty manual batch increments patch. Commit `VERSION` and
`releases/<version>/CHANGELOG.md` together as `release <version>`.
Copy the accepted PR lines verbatim in merge order as Markdown bullets.
An empty batch uses the existing owner-triggered changelog message.

Push only while `main` points to the tested SHA. Record the version commit in
`z-release-run/<run-id>` and create or recover its GitHub Release draft.
Keep a single pending release. An owner can request replacement after
testing a fix at the new tip. Recalculate from the last published release
and remove the superseded draft assets.

**Acceptance.** A patch followed by a minor advances `0.1.0` to `0.2.0`.
An empty manual batch advances it to `0.1.1`. Reproduce the branch race
and confirm that the version commit's parent is always the tested revision.

## 4. Build and publish a local package

Check out the exact draft commit in a clean worktree. Build on a platform for
which the maintainer wants to publish a package. Use top-level `make pkg`
on Linux or the existing PowerShell packager on Windows. The maintainer
checks installation on that platform. One target's package set is enough
to publish.

Run the authenticated local publication command from the version checkout
with the selected file paths. Upload to the matching draft, verify package
digests, tag the exact version commit as `v<version>` and publish with the
committed changelog. Retry reuses matching uploads and verifies a release
that was published before its response was lost.

**Acceptance.** Publish a draft from one local package set, retry a partial
upload, and confirm the public tag, notes and assets. Reject an empty upload,
a different checkout or a mismatched asset.

## 5. Rehearse and enable

Use a disposable repository to rehearse owner authorization, version writes,
draft creation and local publication before activation. Configure the
dedicated release App with Contents write and the `main` rule bypass.
Restrict the App credentials to `main` and enable the schedule after recording
the first release boundary. The owner uses normal GitHub release write
access for local upload and publication.

[Packaging and activation steps](../../../packaging/README.md#publish-a-locally-built-release)
· [Implementation record](implementation.md)
