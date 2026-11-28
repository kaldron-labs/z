"""Exercise checkout acquisition against an isolated local Git remote."""
import json
import os
from pathlib import Path
import pty
import select
import subprocess
import tempfile
import time

src = Path(__file__).resolve().parents[3]
script = src / "zinstall"

with tempfile.TemporaryDirectory(prefix="zinstall-") as scratch:
    root = Path(scratch)
    remote = root / "remote"
    remote.mkdir()
    (remote / "zu/src").mkdir(parents=True)
    (remote / "zfb/src").mkdir(parents=True)
    for name in ("configure.ac", "zu/src/file", "zfb/src/file"):
        (remote / name).touch()
    child = remote / "zconfig"
    child.write_text(
        "#!/usr/bin/env python3\n"
        "import json, os, sys\n"
        "tty = os.isatty(0)\n"
        "with open(os.environ['HANDOFF'], 'a') as log:\n"
        "    print(json.dumps([os.getcwd(), len(sys.argv) - 1, tty]), file=log)\n"
        "if tty:\n"
        "    print('zconfig answer: ', end='', flush=True)\n"
        "    print('received ' + input(), flush=True)\n"
        "sys.exit(42)\n"
    )
    child.chmod(0o755)
    home = root / "home"
    home.mkdir()
    base_env = dict(PATH=os.defpath, HOME=str(home), GIT_CONFIG_NOSYSTEM="1")
    for args in (("init", "-q"), ("add", "."),
                 ("-c", "user.name=Fixture", "-c", "user.email=fixture@example.org",
                  "commit", "-qm", "Fixture")):
        subprocess.run(["git", *args], cwd=remote, env=base_env, check=True)

    work = root / "work"
    work.mkdir()
    bindir = root / "bin"
    bindir.mkdir()
    git = bindir / "git"
    git.write_text(
        "#!/bin/sh\n"
        "printf '%s\\n' \"$@\" >> \"$GIT_LOG\"\n"
        "if [ \"${CLONE_FAIL-}\" = yes ]; then\n"
        "  printf 'partial' > \"$6/partial\"\n"
        "  echo fixture-clone-error >&2\n"
        "  exit 23\n"
        "fi\n"
        "exec /usr/bin/git clone --depth \"$3\" -- \"file://$REMOTE\" \"$6\"\n"
    )
    git.chmod(0o755)
    log, handoff = root / "git.log", root / "handoff.log"
    env = dict(base_env, PATH=f"{bindir}:{os.defpath}", REMOTE=str(remote),
               GIT_LOG=str(log), HANDOFF=str(handoff))

    def run(*args, cwd=work, **overrides):
        return subprocess.run([script, *args], cwd=cwd, env=dict(env, **overrides),
                              start_new_session=True, stdin=subprocess.DEVNULL,
                              text=True, capture_output=True, check=False)

    def check_clone(destination, depth, terminal):
        assert log.read_text().splitlines() == [
            "clone", "--depth", str(depth), "--", "https://github.com/kaldron-labs/z",
            "./" + destination,
        ]
        assert [json.loads(line) for line in handoff.read_text().splitlines()] == [
            [str(work / destination), 0, terminal],
        ]
        log.unlink()
        handoff.unlink()

    assert run("-h").stdout == run("--help").stdout
    for args in (("dest", "0"), ("dest", "abc"), ("dest", "1", "extra"), ("",)):
        result = run(*args)
        assert result.returncode and "Usage:" in result.stderr
    assert not log.exists() and not handoff.exists()

    assert run().returncode == 42
    check_clone("./z", 1, False)
    assert run("with space", "3").returncode == 42
    check_clone("with space", 3, False)
    for args, destination in (
        (("--directory=attached name", "--depth", "4"), "attached name"),
        (("--directory", "separate name", "--depth=4"), "separate name"),
        (("--", "--literal"), "--literal"),
    ):
        assert run(*args).returncode == 42
        check_clone(destination, 1 if destination == "--literal" else 4, False)
    for args in (("--directory", "--depth=2"), ("--depth",), ("--depth=",)):
        result = run(*args)
        assert result.returncode and "Usage:" in result.stderr
    assert not log.exists() and not handoff.exists()
    for cwd in (work / "z", work / "z/zu/src"):
        assert "already inside a Z checkout" in run(cwd=cwd).stderr
    (work / "empty").mkdir()
    (work / "file").touch()
    (work / "link").symlink_to(work / "missing")
    for existing in ("z", "empty", "file", "link"):
        result = run(existing)
        assert result.returncode and existing in result.stderr
    assert not log.exists() and not handoff.exists()
    assert (work / "z/zconfig").read_bytes() == child.read_bytes()

    result = run("failed", CLONE_FAIL="yes")
    assert result.returncode and "fixture-clone-error" in result.stderr
    assert (work / "failed/partial").read_text() == "partial"
    assert not handoff.exists()
    log.unlink()

    def terminal_run(args, answer, *, piped=False, child_answer=False):
        pid, fd = pty.fork()
        if not pid:
            os.chdir(work)
            if piped:
                read_fd, write_fd = os.pipe()
                os.write(write_fd, script.read_bytes())
                os.close(write_fd)
                os.dup2(read_fd, 0)
                os.close(read_fd)
                os.execve("/bin/sh", ["sh", "-s", "--", *args], env)
            os.execve(script, [str(script), *args], env)

        data = bytearray()

        def wait_for(marker):
            deadline = time.monotonic() + 10
            while marker not in data and time.monotonic() < deadline:
                if select.select([fd], [], [], 0.1)[0]:
                    data.extend(os.read(fd, 4096))
            assert marker in data, data

        try:
            wait_for(b"]: ")
            os.write(fd, answer)
            if child_answer:
                wait_for(b"zconfig answer: ")
                os.write(fd, b"next answer\n")
                wait_for(b"received next answer")
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                exited, status = os.waitpid(pid, os.WNOHANG)
                if exited:
                    pid = 0
                    return os.waitstatus_to_exitcode(status)
                time.sleep(0.025)
            raise AssertionError("installer did not exit")
        finally:
            if pid:
                try:
                    os.kill(pid, 9)
                except ProcessLookupError:
                    pass
                os.waitpid(pid, 0)
            os.close(fd)

    assert terminal_run(["proposed", "2"], b"edited path\n", piped=True,
                        child_answer=True) == 42
    check_clone("edited path", 2, True)
    assert not (work / "proposed").exists()
    assert terminal_run(["eof"], b"\x04", child_answer=True) == 42
    check_clone("eof", 1, True)
    (work / "z").rename(work / "first-z")
    assert terminal_run([], b"\x04", child_answer=True) == 42
    check_clone("./z", 1, True)
    assert terminal_run(["cancelled"], b"\x03") != 0
    assert not (work / "cancelled").exists()
    assert not log.exists() and not handoff.exists()
print("zinstall checks passed")
