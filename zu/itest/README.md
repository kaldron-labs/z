# Zu integration tests

Run the zconfig and zinstall fixtures directly from an unconfigured source tree
as a non-root user. The fixtures use Python 3 and the installer suite uses Git.

```sh
for suite in cli sdk cross deps tui installer; do
  sh zu/itest/zconfig/run.sh "$suite" || exit
done
```

From a configured Linux build tree, `make -C zu/itest test` runs the same
suites through ZuTest.
