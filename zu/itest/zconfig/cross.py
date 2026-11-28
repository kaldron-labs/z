"""Record a fully specified cross invocation while trapping probe tools."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

src = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory(prefix="zconfig-cross-") as scratch:
    root = Path(scratch)
    for directory in ("zu/src", "zfb/src", "bin", "home", "host-tools"):
        (root / directory).mkdir(parents=True)
    shutil.copy2(src / "zconfig", root / "zconfig")
    (root / "configure.ac").touch()
    programs = {
        "configure": "#!/usr/bin/python3\n"
        "import json, os, sys\n"
        "print(json.dumps([sys.argv[1:], dict(os.environ)], sort_keys=True))\n",
        "bin/uname": '#!/bin/sh\ncase "$1" in -s) echo "${RUNNING_OS:-Linux}";; -m) echo x86_64;; esac\n',
    }
    for tool in ("pkg-config", "pkgconf", "clang", "clang++", "gcc", "g++",
                 "x86_64-w64-mingw32-gcc", "x86_64-w64-mingw32-g++"):
        programs[f"bin/{tool}"] = '#!/bin/sh\necho "$0" >> "$PROBE_LOG"\nexit 41\n'
    for name, body in programs.items():
        path = root / name
        path.write_text(body)
        path.chmod(0o755)

    probe_log = root / "probes"
    env = dict(PATH=f"{root / 'bin'}:{os.defpath}", HOME=str(root / "home"),
               PROBE_LOG=str(probe_log), Z_BUILD_TOOLS_DIR=str(root / "host-tools"),
               CC="custom-cc", CXX="custom-cxx", CPPFLAGS="-I/target/include",
               LDFLAGS="-L/target/lib", PCRE_CPPFLAGS="", PCRE_LDFLAGS="", PCRE_LIBS="-lpcre")
    for stem in ("CK", "HWLOC", "CARES", "CRYPTO", "SQLITE"):
        env[stem + "_CFLAGS"] = ""
        env[stem + "_LIBS"] = "-l" + stem.lower()

    options = [
        "--non-interactive", "--compiler", "clang", "-ax86-64-v2",
        "--sqlite", "--no-postgres", "--no-gtk", "--no-brotli",
        "--no-flatbuffers-interop", "--no-protobuf-interop", "--no-quickfix",
        str(root / "target prefix"),
    ]

    def invoke(target, args=options, environment=env):
        return subprocess.run([root / "zconfig", *target, *args], cwd=root, env=environment,
                              stdin=subprocess.DEVNULL, capture_output=True, text=True)

    def record(target, args=options, environment=env):
        result = invoke(target, args, environment)
        assert result.returncode == 0, result
        return json.loads(result.stdout)

    result = record(["-m"])
    assert result == record(["--target", "windows"]) == record(["--target=windows"])
    args, build_env = result
    assert "--build=x86_64-pc-linux-gnu" in args
    assert "--host=x86_64-w64-mingw32" in args
    assert "--enable-zutcp=no" in args
    assert "--with-sqlite=yes" in args
    assert build_env["Z_COMPILER_FAMILY"] == "clang"
    assert build_env["CC"] == "custom-cc --target=x86_64-w64-mingw32"
    assert build_env["CXX"] == "custom-cxx --target=x86_64-w64-mingw32"
    for name in ("CK_CFLAGS", "CK_LIBS", "CPPFLAGS", "LDFLAGS", "Z_BUILD_TOOLS_DIR"):
        assert build_env[name] == env[name]
    missing = dict(env)
    del missing["CK_CFLAGS"]
    result = invoke(["-m"], environment=missing)
    assert result.returncode and "CK_CFLAGS" in result.stderr and not result.stdout
    gcc_args, gcc_env = record(["-m"], [*options, "--compiler=gcc"],
                               {k: v for k, v in env.items() if k not in ("CC", "CXX")})
    assert "--host=x86_64-w64-mingw32" in gcc_args
    assert gcc_env["CC"] == "x86_64-w64-mingw32-gcc"
    linux_args, _ = record(["--target=linux"], [
        *options, "--no-zutcp", "--no-pkt-xdp", "--no-pkt-packet",
        "--no-pkt-dpdk", "--no-pkt-mlx", "--no-pkt-sf", "--no-dbus",
    ], dict(env, RUNNING_OS="MSYS_NT"))
    assert "--build=x86_64-w64-mingw32" in linux_args
    assert "--host=x86_64-pc-linux-gnu" in linux_args
    assert not probe_log.exists()
print("zconfig cross handoff checks passed")
