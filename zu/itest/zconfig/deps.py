"""Exercise native dependency provisioning without invoking real package managers."""
from pathlib import Path
import tempfile

from fixture import native_checkout
from terminal import terminal_run

configs = [
    ("debian", "apt-get", "pkg-config"),
    ("fedora", "dnf", "pkgconf-pkg-config"),
    ("arch", "pacman", "pkgconf"),
    ("opensuse-tumbleweed", "zypper", "/usr/bin/pkg-config"),
]

with tempfile.TemporaryDirectory(prefix="zconfig-deps-") as scratch:
    root = Path(scratch) / "source"
    env = native_checkout(root)
    os_release = root / "os-release"
    configure_log = root / "configure.json"
    install_log = root / "install.log"
    package_config = root / "bin" / "pkgconf-fixture"
    download_log = root / "download.log"
    env.update(TERM="xterm", PKG_CONFIG=str(package_config),
               ZCONFIG_OS_RELEASE=str(os_release), CONFIGURE_RECORD=str(configure_log),
               INSTALL_LOG=str(install_log), DOWNLOAD_LOG=str(download_log),
               PROVIDER=str(root / "bin" / "pkg-config"))
    cmd = [
        str(root / "zconfig"),
        "--target=linux", "--compiler=clang", "--architecture=x86-64-v2",
        "--build=release", "--no-build-asan", "--no-build-coverage", "--no-build-profiling",
        "--no-zutcp", "--no-pkt-xdp", "--no-pkt-packet", "--no-pkt-dpdk", "--no-pkt-mlx",
        "--no-pkt-sf", "--no-sqlite", "--no-postgres", "--no-gtk", "--no-dbus",
        "--no-brotli", "--no-flatbuffers-interop", "--no-protobuf-interop",
        "--no-quickfix", "--no-net-filter", "--no-qlog",
    ]

    def tool(name, body):
        path = root / "bin" / name
        path.write_text("#!/bin/sh\n" + body + "\n")
        path.chmod(0o755)

    for _, manager, _ in configs:
        tool(manager, 'exit 91')
    tool("sudo", '''
printf '%s\n' "$@" > "$INSTALL_LOG"
case ${PACKAGE_RESULT-ok} in
  failed) exit 2 ;;
  outdated) printf '#!/bin/sh\nexit 1\n' > "$PKG_CONFIG"; chmod +x "$PKG_CONFIG" ;;
  *) cp "$PROVIDER" "$PKG_CONFIG" ;;
esac
''')
    tool("curl", '''
printf '%s\n' "$@" > "$DOWNLOAD_LOG"
while [ "$#" -gt 1 ]; do
  if [ "$1" = -o ]; then printf 'corrupt archive' > "$2"; exit; fi
  shift
done
exit 1
''')
    location = b"Dependency installation location"
    confirmation = b"system-wide using sudo?"
    for distro, manager, provider in configs:
        os_release.write_text(f'ID="{distro}"\n')
        status, output = terminal_run(root, env, cmd, [(location, b"2"), (confirmation, b"y")])
        assert status == 0 and configure_log.exists(), output
        args = install_log.read_text().splitlines()
        assert args[0] == manager and args[-1] == provider, args
        assert not download_log.exists()
        package_config.unlink()
        configure_log.unlink()
        install_log.unlink()

    status, output = terminal_run(root, env, cmd, [(location, b"2"), (confirmation, b"\r")])
    assert status != 0 and b"installation declined" in output
    assert not configure_log.exists() and not install_log.exists()

    status, output = terminal_run(root, env, [*cmd, "--non-interactive"], [])
    assert status != 0 and b"pkg-config" in output and location not in output
    assert not configure_log.exists() and not install_log.exists()

    status, output = terminal_run(root, env, cmd, [(location, b"1")])
    assert status != 0 and b"checksum mismatch" in output, output
    assert download_log.exists() and not configure_log.exists() and not install_log.exists()
    download_log.unlink()

    for result in ("failed", "outdated"):
        status, output = terminal_run(root, dict(env, PACKAGE_RESULT=result), cmd,
                                      [(location, b"2"), (confirmation, b"y")])
        assert status != 0 and b"checksum mismatch" in output, output
        assert download_log.exists() and install_log.exists() and not configure_log.exists()
        download_log.unlink()
        install_log.unlink()
print("zconfig dependency installation checks passed")
