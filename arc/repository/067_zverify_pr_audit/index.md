# Require zverify on pull requests

The [pull request audit](../../../.github/workflows/zverify.yml) runs
`zverify --change` on GitHub's proposed merge against its base parent.
Every pull request gets an audit, including changes that select no supported
files. A verifier failure fails the `zverify PR audit` check. The `main`
ruleset requires that check and allows organization owners to bypass it.
