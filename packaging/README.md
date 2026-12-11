# Packaging Z

After configuring Z on Linux, run `make pkg` from the checkout. It reads the
host distribution ID and its family from `os-release` and writes the finished
packages to `packages/` in the checkout.

| Linux family | Native recipe | Output |
| --- | --- | --- |
| [Debian and Ubuntu](debian/) | CPack DEB | Per-module runtime packages, tools, bundle metapackages, `zof-dev`, and debug symbols |
| [Arch](arch/) | makepkg with a generated PKGBUILD | `zof` SDK in `.pkg.tar.zst` format with the default makepkg compression |
| [Red Hat, Fedora and derivatives](redhat/) | CPack RPM using rpmbuild | `zof` SDK in RPM format |

`make pkg` uses the same native configuration selection as `make`. Set
`Z_BUILD_DIR` to select another build. Packaging compiles the selected
production components with the configured compiler in a separate Release tree
under `<selected-build>/pkg/<family>`, using the distribution's `/usr`
layout. Run the build on the distribution and architecture where the packages
will be installed. Dependencies used by the SDK must also be available on the
installation host at compatible versions. PostgreSQL server extensions use their
[separate PGXS install component](../zdb_pq/README.md#postgresql-type-extension).

Packaging carries the configured ZdbPQ storage choice into its Release tree.
The `runtime-db_pq` component ships `/usr/share/zof/zdb_pq/display-v1.sql`
in both builds. Schema owners can apply this file from a client when working
with portable storage. [SQL inspection](../zdb_pq/README.md#sql-inspection)

The [Windows SDK ZIP](windows/), [Conan recipe](conan/), and
[contributor images](images/) have separate local build instructions.

## Release utilities

Install the Node.js packaging dependencies with
`pnpm --dir packaging install --frozen-lockfile --ignore-scripts` from the
checkout root. Use `npm --prefix packaging ci --ignore-scripts` when pnpm
is unavailable. [Source archive verification](../docs/build.md#source-archive-verification)
describes the archive commands and their host prerequisites. The PostgreSQL
verification command also uses Node.js and `xmllint` to check its CTest report.

## Publish a locally built release

The [Z release workflow](../.github/workflows/release.yml) checks nightly
at 02:37 UTC for merged PRs through `main` and reports the SHA to test.
An active organization owner runs the tests locally and dispatches the
workflow with that SHA. The workflow calculates the highest PR impact
since the last release, commits `VERSION` and the changelog together as
`release <version>`, and opens a draft for that commit. An owner dispatch
with an empty batch increments patch.

### Test and prepare a version

On Linux x86-64, use the local Docker test wrapper to run the full GCC Release
unit suite against a clean archive of the selected commit. It prints the
tested SHA after every suite passes.

```sh
git fetch origin main
packaging/release-linux test origin/main
```

Dispatch **Z release** from `main` in Actions with the printed SHA in
`tested_sha`. If `main` advances before the version commit lands, test the
new tip and dispatch again. The job summary identifies the version commit.
The draft uses the exact changelog under `releases/<version>/CHANGELOG.md`.

### Build and upload a package

Fetch the version commit and make a clean worktree for it.

```sh
git fetch origin main
git worktree add --detach ../z-release VERSION_COMMIT_SHA
cd ../z-release
```

On the Linux distribution and architecture you intend to support, build with
GCC and use the native package recipe. On Debian and Ubuntu, include all
DEBs needed for the installation. Use a fresh checkout so the output only
contains packages from this build.

```sh
./zconfig.sh --non-interactive --compiler gcc --build release --components all --profile consumer
make -j1 pkg
```

On Windows, use the [MinGW build setup](windows/) with the `all`
component selection, then package and verify the resulting SDK.

```powershell
cmake --preset mingw-release -DZ_COMPONENTS=all -DZ_BUILD_PROFILE=consumer
cmake --build --preset mingw-release
./packaging/windows/package-sdk.ps1 -BuildDirectory 'build/mingw-release' -OutputDirectory '../release'
$version = (Get-Content -Raw VERSION).Trim()
./packaging/windows/verify-sdk.ps1 -Archive "../release/zof-$version-windows-x64-gcc.zip" -Cache $cache -AllComponents
```

On Linux, install the exact package output in a clean matching environment
and run the [Foundation SDK consumer](tests/foundation/).

From the same release checkout, authenticate with `gh auth login` as a user
who can publish releases for the repository. Pass the exact package paths
to the publication command. The first example is for the Bash shell on Linux.
The second example is for PowerShell on Windows.

```sh
shopt -s nullglob
assets=(packages/*.deb packages/*.ddeb packages/*.rpm packages/*.pkg.tar.zst)
GH_TOKEN="$(gh auth token)" GITHUB_REPOSITORY=kaldron-labs/z \
  node packaging/release-stage publish "${assets[@]}"
```

```powershell
$env:GH_TOKEN = gh auth token
$env:GITHUB_REPOSITORY = 'kaldron-labs/z'
$version = (Get-Content -Raw VERSION).Trim()
$archive = "../release/zof-$version-windows-x64-gcc.zip"
node packaging/release-stage publish $archive "$archive.sha256"
Remove-Item Env:GH_TOKEN
```

The command stages the requested files, verifies their SHA-256 digests,
and publishes the draft once the upload is complete. One target's
package or package set is sufficient. The release tag points to the
version commit used for packaging.

### Recover

For an interrupted upload, run the publication command again from the same
commit with the complete original file list. Matching uploads are reused.
If publication succeeded but the response was lost, the command confirms
the existing release tag, notes, and package digests.

If a version commit exists and its draft is missing, dispatch **Z release**
again with the inputs left blank. The workflow recovers the pending version.
To replace an unpublished version after a source fix, merge the fix, test the
new `main` locally, then dispatch with `tested_sha` and `replace_version`.
Give the unpublished version without the `v` prefix. The workflow includes
later merged PRs in the replacement and discards the superseded draft assets.

### Activate a repository

1. Rehearse version selection, draft creation, local upload, recovery and
   publication on a disposable repository. Keep `zverify PR audit` and
   `PR version impact` required on production `main`.
2. Save the current first-parent `main` commit in the Actions repository
   variable `Z_RELEASE_BASELINE`.
3. Install a dedicated GitHub App on the repository with Contents write and
   an always-bypass entry on the `main` ruleset. Set
   `Z_RELEASE_APP_CLIENT_ID` and set `Z_RELEASE_WRITER` to the App bot's
   GitHub noreply email.
4. Restrict the `z-release-writer` environment to `main` and store
   `Z_RELEASE_APP_PRIVATE_KEY` there. Set the repository secret
   `Z_RELEASE_OWNER_READ_TOKEN` to an organization membership read credential.
5. Verify that only an active organization owner can trigger version writes.
   Set `Z_RELEASE_ENABLED` to `true` to enable the nightly batch check.
