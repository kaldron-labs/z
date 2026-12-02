"""Exercise Linux onboarding from an archive on a minimal Ubuntu image."""

from pathlib import Path
import sys

import pexpect


CHECK_MISSING = """
for tool in git gcc clang cmake ninja make; do
    if command -v "$tool"; then exit 1; fi
done
"""
PIPED = "cat /input/zinstall.sh | sh -s --"
CHECK_ARGUMENTS = """
sh /input/zinstall.sh --help | grep -Fx 'Usage: zinstall [OPTIONS] [DIRECTORY [DEPTH]]'
reject_argument() {
    diagnostic=$1
    shift
    status=0
    sh /input/zinstall.sh "$@" 2>/tmp/z-install-argument.log || status=$?
    test "$status" -eq 1
    grep -Fx "zinstall: $diagnostic" /tmp/z-install-argument.log
}
reject_argument 'compiler must be gcc or clang' --compiler msvc
reject_argument 'depth must be a positive integer' --depth=0
reject_argument 'scope must be system, user, or local' --scope invalid
reject_argument 'unknown option: --global' --global
reject_argument 'unknown option: -g' -g
"""


def exercise(image, work, scenario):
    args = ["run", "--rm", "-it", "--memory", "4g", "--memory-swap", "4g",
            "--volume", f"{work}:/input:ro", "--workdir", "/home/ubuntu",
            "--env", "TERM=xterm",
            "--env", "GIT_CONFIG_COUNT=2",
            "--env", "GIT_CONFIG_KEY_0=url.file:///input/repository.git.insteadOf",
            "--env", "GIT_CONFIG_VALUE_0=https://github.com/kaldron-labs/z",
            "--env", "GIT_CONFIG_KEY_1=safe.directory",
            "--env", "GIT_CONFIG_VALUE_1=/input/repository.git"]
    if scenario in ("unavailable", "decline"):
        args += ["--network", "none"]
    if scenario == "approve":
        command = f"""{CHECK_MISSING}
{PIPED} --depth=1 --directory 'piped checkout'
grep -Fx 'Z_COMPONENTS:STRING=foundation;sqlite' 'piped checkout/build/clang-release/CMakeCache.txt'
grep -q '^build zi-examples:' 'piped checkout/build/clang-release/build.ninja'
grep -Eq '^CMAKE_CXX_COMPILER:[^=]+=.*/clang\\+\\+$' 'piped checkout/build/clang-release/CMakeCache.txt'
pkg-config --exists 'sqlite3 >= 3.37.0'
PKG_CONFIG_PATH="$PWD/piped checkout/deps/lib/pkgconfig" pkg-config --exists libpcre
make --version
git -C 'piped checkout' rev-parse --is-shallow-repository | grep -Fx true
sh /input/zinstall.sh --non-interactive --directory=downloaded --depth 1 --compiler=clang
grep -Fx 'Z_COMPONENTS:STRING=all' downloaded/build/clang-release/CMakeCache.txt
grep -q '^build bin/zdash:' downloaded/build/clang-release/build.ninja
git -C downloaded rev-parse --is-shallow-repository | grep -Fx true
touch downloaded/local-marker
sh /input/zinstall.sh --non-interactive --directory=downloaded --compiler=clang > installer-rerun.log
grep -Fx 'Updating existing Z checkout in downloaded' installer-rerun.log
test -f downloaded/local-marker
grep -Fx 'Z_COMPONENTS:STRING=all' downloaded/build/clang-release/CMakeCache.txt
"""
    else:
        options = " --non-interactive --scope invalid" if scenario == "unattended" else ""
        argument_checks = CHECK_ARGUMENTS if scenario == "unattended" else ""
        command = f"""{CHECK_MISSING}
{argument_checks}
status=0
{PIPED}{options} || status=$?
test "$status" -eq 1
if command -v git; then exit 1; fi
test ! -e z
"""
    # Inspect sudo's audit log as root after the regular user's installer exits.
    launch = """
set -e
runuser -u ubuntu -- sh -ec "$1"
case "$2" in
    unattended|decline) test ! -s /var/log/z-bootstrap-sudo ;;
    *) test -s /var/log/z-bootstrap-sudo ;;
esac
"""
    print(f"Linux installer scenario {scenario}", flush=True)
    child = pexpect.spawn("docker", [*args, image, "sh", "-c", launch, "sh", command, scenario],
                          encoding="utf-8", timeout=300)
    child.logfile_read = sys.stdout
    try:
        if scenario != "unattended":
            child.expect_exact(["> 1. local", "Checkout directory ["])
            if scenario == "approve":
                if child.match != "> 1. local":
                    raise AssertionError("The installer prompted for an explicit checkout directory")
            else:
                if child.match != "Checkout directory [":
                    raise AssertionError("The installer skipped the default checkout directory prompt")
                child.sendline("")
                child.expect_exact("> 1. local")
            if scenario == "unavailable":
                child.send("\r")
                child.expect_exact("Install Git")
                child.expect_exact("> 1. local - Keep local scope")
                child.expect_exact("2. system - Install with sudo apt-get")
                child.send("2")
            else:
                child.send("\x1b" if scenario == "decline" else "\x1b[A\r")
        if scenario == "approve":
            child.expect_exact("> 1. clang")
            child.send("\x1b[B")
            child.expect_exact("> 2. gcc")
            child.send("\x1b[Z\r")
            child.expect_exact("> 1. release")
            child.send("\r")
            child.expect_exact("> 1. all - All libraries and applications for this platform, including zdash")
            child.expect_exact("6. postgres - Z database with the PostgreSQL backing store and native types")
            child.expect_exact("9. custom")
            child.send("9")
            child.expect_exact("Component or bundle names (comma-separated): ")
            child.sendline("foundation,sqlite")
            child.expect_exact("> 1. consumer - Enable production libraries, applications, and examples")
            child.expect_exact("2. contributor - Include test, interoperability and benchmarking dependencies")
            child.send("1")
            child.expect(pexpect.EOF)
        else:
            diagnostic = {
                "unattended": "scope must be system, user, or local",
                "decline": "Selection cancelled.",
                "unavailable": "APT could not refresh its package index.",
            }[scenario]
            child.expect_exact(diagnostic)
            child.expect(pexpect.EOF)
    finally:
        child.close()
    if child.exitstatus != 0:
        raise SystemExit(f"{scenario} installer check failed with status {child.exitstatus}")


if __name__ == "__main__":
    image, directory = sys.argv[1:]
    for name in ("unattended", "decline", "unavailable", "approve"):
        exercise(image, Path(directory).resolve(), name)
