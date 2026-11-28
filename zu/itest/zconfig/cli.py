"""Compare the pre-configure CLI against a recording configure."""
import json
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

from fixture import native_checkout

fixtures = Path(__file__).resolve().parent

with tempfile.TemporaryDirectory(prefix="zconfig-cli-") as scratch:
    root = Path(scratch) / "Z checkout's source"
    env = native_checkout(root)
    pguint128 = root / "zdb_pq/ext/pguint128/Makefile"

    def invoke(*args, cwd=root):
        return subprocess.run(
            [root / "zconfig", *args], cwd=cwd, env=env, stdin=subprocess.DEVNULL,
            text=True, capture_output=True, check=False,
        )

    def record(*args, cwd=root):
        result = invoke("--non-interactive", *args, cwd=cwd)
        assert result.returncode == 0, result.stderr
        return json.loads(result.stdout)

    def error(*args, message, cwd=root):
        result = invoke(*args, cwd=cwd)
        assert result.returncode and message in result.stderr, result
        assert not result.stdout, result

    help_text = invoke("--help")
    assert help_text.returncode == 0
    assert help_text.stdout == invoke("-h").stdout
    lines = help_text.stdout.splitlines()
    outline = [
        (2, "--target"), (2, "--architecture"), (2, "--compiler"), (2, "--build"),
        (4, "--build-asan"), (4, "--build-coverage"), (4, "--build-profiling"),
        (2, "--zutcp"), (2, "Packet I/O backends"), (4, "--pkt-xdp"),
        (4, "--pkt-packet"), (4, "--pkt-dpdk"), (4, "--pkt-mlx"), (4, "--pkt-sf"),
        (2, "Network testing options"), (4, "--net-filter"), (4, "--qlog"),
        (2, "Database backends"), (4, "--sqlite"), (4, "--postgres"),
        (6, "--pgext"), (2, "Desktop UI"), (4, "--gtk"),
    ]
    assert [(indent, label) for line in lines for indent, label in outline
            if re.match(rf"^ {{{indent}}}{re.escape(label)}(?: |:)", line)] == outline

    assert record("--target", "linux", "--architecture", "x86-64-v2",
                  "--compiler", "clang", "--build", "debug") == record(
        "--target=linux", "--architecture=x86-64-v2", "--compiler=clang", "--build=debug")

    legacy = (fixtures / "legacy.txt").read_text().strip()
    for entry in legacy.split("\n\n"):
        command, *output = entry.splitlines()
        args = shlex.split(command)[2:]
        # The new compiler default can select Clang. Pin GCC for legacy
        # recordings whose compiler was left to configure.
        if "CC=" in output:
            args.insert(0, "--compiler=gcc")
        result = record(*args)
        for arg in output:
            if arg.startswith(("--prefix=", "--with-quickfix=", "--disable-static")):
                assert arg in result["args"], (args, arg)
            if arg in ("--with-pq=no", "--with-gtk=no"):
                assert arg in result["args"], (args, arg)
        for key in ("CC", "CXX"):
            expected = next(line.split("=", 1)[1] for line in output if line.startswith(key + "="))
            if expected:
                assert result[key] == expected, (args, key)
        for key in ("CFLAGS", "CXXFLAGS", "LDFLAGS"):
            expected = next(line.split("=", 1)[1] for line in output if line.startswith(key + "="))
            expected = [flag.replace("CHECKOUT", str(root)) for flag in expected.split()]
            actual = [flag for flag in shlex.split(result[key])
                      if str(root / "home/.local") not in flag]
            # Legacy diagnostics now travel through the configure switches
            # that generate the installed configuration header.
            for flag, option in (("-DZiMultiplex_FILTER", "--enable-net-filter=yes"),
                                 ("-DZquic_DEBUG", "--enable-qlog=yes")):
                if flag in expected:
                    assert option in result["args"], (args, option)
                    expected.remove(flag)
            assert sorted(actual) == sorted(expected), (args, key, actual, expected)
    assert (root / "autoreconf.args").read_text().strip() == "-fi"

    for args, mode in ((("-D", "--build=release"), "-DNDEBUG"),
                       (("--build=release", "-D"), "-DZDEBUG")):
        result = record(*args)
        assert mode in shlex.split(result["CFLAGS"])
        assert "-fsanitize=address" in shlex.split(result["CFLAGS"])
        assert "-fsanitize=address" in shlex.split(result["LDFLAGS"])
    result = record("--build-asan", "-d", "--no-qlog")
    assert "-fsanitize=address" not in shlex.split(result["CFLAGS"] + result["LDFLAGS"])
    assert "--enable-qlog=no" in result["args"]
    assert "--enable-net-filter=yes" in result["args"]
    assert "--with-pq=yes" in record("-P", "--postgres")["args"]
    assert "--with-pq=no" in record("--postgres", "-P")["args"]
    result = record("--architecture", "x86-64", "-ax86-64-v3",
                    "--compiler=gcc", "--compiler", "clang", "-k/SDK with space",
                    "--", "-prefix with space", cwd=root / "zu/src")
    assert result["CC"] == "clang"
    assert "-march=x86-64-v3" in shlex.split(result["CFLAGS"])
    assert "--with-quickfix=/SDK with space" in result["args"]
    assert "--prefix=-prefix with space" in result["args"]

    error("--build", "--gtk", message="--build requires a value")
    error("--target=other", message="invalid target")
    error("--architecture=not valid", message="invalid architecture")
    error("-La", message="requires a value")
    error("-z", message="unknown option")
    error("--gtk=yes", message="unknown option")
    error("--no-such-feature", message="unknown option")
    error("/first", "/second", message="unexpected positional argument")
    error("--no-postgres", "--pgext", message="requires PostgreSQL")
    error("-m", "/opt/z", message="--compiler --architecture")
    error("-mM", message="unavailable on Windows")
    error(cwd=Path(scratch), message="use zinstall")
    pguint128.unlink()
    assert "--enable-pgext=no" in record("--postgres", "--no-pgext")["args"]
    error("--non-interactive", "--postgres", "--pgext",
          message="missing zdb_pq/ext/pguint128/Makefile")
print("zconfig CLI checks passed")
