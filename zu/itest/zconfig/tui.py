"""Exercise the terminal menu as a foreground process under POSIX shells."""
import json
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile

from fixture import native_checkout
from terminal import terminal_run


with tempfile.TemporaryDirectory(prefix="zconfig-tui-") as scratch:
    root = Path(scratch) / "checkout"
    env = native_checkout(root)
    log = root / "configure.json"
    env.update(TERM="xterm", CONFIGURE_RECORD=str(log))
    common = [
        "--target=linux", "--compiler=clang", "--architecture=x86-64-v2",
        "--no-build-asan", "--no-build-coverage", "--no-build-profiling",
        "--no-zutcp", "--no-pkt-xdp", "--no-pkt-packet", "--no-pkt-dpdk", "--no-pkt-mlx",
        "--no-pkt-sf", "--no-sqlite", "--no-postgres", "--no-gtk", "--no-dbus",
        "--no-brotli", "--no-flatbuffers-interop", "--no-protobuf-interop",
        "--no-quickfix", "--no-net-filter",
    ]
    script = str(root / "zconfig")
    shell_commands = [[script]]
    for name, args in (("dash", []), ("bash", ["--posix"]), ("busybox", ["ash"])):
        path = shutil.which(name)
        if path:
            shell_commands.append([path, *args, script])
        else:
            print(f"zconfig TUI fixture skipped unavailable shell: {name}")

    def record():
        result = json.loads(log.read_text())
        log.unlink()
        return result

    subprocess.run([script, *common, "--non-interactive", "--build=debug", "--no-qlog"],
                   cwd=root, env=env, stdin=subprocess.DEVNULL, check=True)
    cli = record()
    for command in shell_commands:
        status, output = terminal_run(root, env, [*command, *common], [
            (b"Build mode", b"2"),
            (b"QUIC qlog", b"\x1b[B\r"),
        ])
        assert status == 0 and b"\x1b[?25h" in output, output
        assert record() == cli
        assert b"Target operating system" not in output
        assert b"Native compiler" not in output

    qlog = b"QUIC qlog"
    for mode, keys, selection in (
        ("debug", b"\r", "yes"),
        ("release", b"\r", "no"),
        ("release", b"y", "yes"),
        ("debug", b"N", "no"),
        ("release", b"\t\r", "yes"),
        ("release", b"\x1b[Z\r", "yes"),
        ("release", b"\x1bOA\r", "yes"),
        ("debug", b"\x1bOB\r", "no"),
        ("release", b"1", "yes"),
        ("debug", b"\x1b[19~\r", "yes"),
    ):
        status, output = terminal_run(root, env, [script, *common, "--build=" + mode],
                                      [(qlog, keys)])
        assert status == 0, output
        assert "--enable-qlog=" + selection in record()["args"], output

    cmd = [script, *common, "--build=debug"]
    for signum in (signal.SIGHUP, signal.SIGINT, signal.SIGTERM, signal.SIGTSTP):
        status, output = terminal_run(root, env, cmd, [(qlog, signum)])
        assert status != 0 and b"\x1b[?25h" in output and not log.exists(), output
    status, output = terminal_run(root, env, cmd, [(qlog, b"\x04")])
    assert status != 0 and b"\x1b[?25h" in output and not log.exists(), output

    status, output = terminal_run(root, dict(env, TERM="dumb"), cmd,
                                  [(b"Choice (press Enter to submit)", b"2\n")])
    assert status == 0 and "--enable-qlog=no" in record()["args"], output
    status, output = terminal_run(root, env, cmd, [(qlog, "resize"), (qlog, b"\r")])
    assert status == 0 and "--enable-qlog=yes" in record()["args"], output

    status, output = terminal_run(root, env, [script, *common, "--non-interactive"], [])
    assert status == 0 and qlog not in output, output
    assert "--enable-qlog=no" in record()["args"]
print("zconfig terminal menu checks passed")
