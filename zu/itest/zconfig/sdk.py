"""Check native SDK choices and failure before the configure boundary."""
import json
from pathlib import Path
import subprocess
import tempfile

from fixture import native_checkout


with tempfile.TemporaryDirectory(prefix="zconfig-sdk-") as scratch:
    root = Path(scratch) / "source"
    env = native_checkout(root)
    base = ["--non-interactive", "--compiler=clang", "--architecture=x86-64-v2",
            "--no-postgres", "--no-gtk"]
    command = [root / "zconfig", *base]

    def invoke(args=(), **overrides):
        return subprocess.run([*command, *args], cwd=root, env=dict(env, **overrides),
                              stdin=subprocess.DEVNULL, capture_output=True, text=True)

    def record(args=(), **overrides):
        result = invoke(args, **overrides)
        assert result.returncode == 0, result
        return json.loads(result.stdout)

    def fails(message, args=(), **overrides):
        result = invoke(args, **overrides)
        assert result.returncode and not result.stdout and message in result.stderr, result

    assert "--with-sqlite=yes" in record()["args"]
    native_baseline = [arg for arg in command if not str(arg).startswith("--architecture=")]
    arm = subprocess.run(native_baseline, cwd=root, env=dict(env, FIXTURE_CPU="aarch64"),
                         stdin=subprocess.DEVNULL, capture_output=True, text=True, check=True)
    assert "-march=armv8-a" in json.loads(arm.stdout)["CFLAGS"]
    assert "--with-sqlite=no" in record(COMPILER_REJECT="sqlite3_open")["args"]
    fails("sqlite3", ["--sqlite"], COMPILER_REJECT="sqlite3_open")
    assert "--with-sqlite=no" in record(["--no-sqlite"],
                                         COMPILER_REJECT="sqlite3_open")["args"]
    opts = ["--no-pkt-xdp", "--no-pkt-packet"]
    fails("NFT_TABLE_F_OWNER", opts, COMPILER_REJECT="NFT_TABLE_F_OWNER")
    fails("AF_XDP/BPF", COMPILER_REJECT="XDP_UMEM_REG")
    assert "--enable-pkt-xdp=no" in record(opts, COMPILER_REJECT="XDP_UMEM_REG")["args"]
    fails("libcrypto", COMPILER_REJECT="EVP_PKEY_encapsulate_init")
    fails("pcre_compile2", COMPILER_REJECT="pcre_compile2")
    fails("pkg-config", PKG_CONFIG="missing-zconfig-fixture-pkg-config")
    (root / "bin/pkg-config").rename(root / "bin/pkgconf")
    assert "--with-sqlite=yes" in record(PKG_CONFIG="pkgconf")["args"]
print("zconfig native SDK checks passed")
