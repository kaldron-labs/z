"""Exercise Linux onboarding from an archive on a minimal Ubuntu image."""

from pathlib import Path
import sys

import pexpect


SCOPE = "Dependency scope [local] (system/user/local): "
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
grep -Fx 'Z_COMPONENTS:STRING=foundation;sqlite' 'piped checkout-build/clang-release/CMakeCache.txt'
grep -Eq '^CMAKE_CXX_COMPILER:[^=]+=.*/clang\\+\\+$' 'piped checkout-build/clang-release/CMakeCache.txt'
pkg-config --exists 'sqlite3 >= 3.37.0'
PKG_CONFIG_PATH="$PWD/piped checkout/deps/lib/pkgconfig" pkg-config --exists libpcre
make --version
git -C 'piped checkout' rev-parse --is-shallow-repository | grep -Fx true
sh /input/zinstall.sh --non-interactive --directory=downloaded --depth 1 --compiler=clang
grep -Fx 'Z_COMPONENTS:STRING=foundation' downloaded-build/clang-release/CMakeCache.txt
git -C downloaded rev-parse --is-shallow-repository | grep -Fx true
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
            child.expect_exact("Clone directory [")
            child.sendline("")
            child.expect_exact(SCOPE)
            child.sendline("invalid" if scenario == "decline" else "system")
        if scenario == "approve":
            for prompt, answer in (("Compiler [clang]: ", ""), ("Build [release]: ", ""),
                                   ("Components [foundation]: ", "foundation,sqlite"),
                                   ("Profile [consumer]: ", "")):
                child.expect_exact(prompt)
                child.sendline(answer)
            child.expect(pexpect.EOF)
        else:
            diagnostic = {
                "unattended": "scope must be system, user, or local",
                "decline": "scope must be system, user, or local",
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
