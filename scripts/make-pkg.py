#!/usr/bin/env python3
"""Build native Linux packages for the production selection used by Make."""

import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def distro_family():
    if platform.system() != "Linux":
        sys.exit("make pkg requires Linux")
    family = subprocess.check_output([ROOT / "scripts/linux-family"], text=True).strip()
    if family not in ("debian", "arch", "redhat"):
        sys.exit(f"make pkg: unsupported distribution {family} (expected Debian, Arch or Red Hat family)")
    return family


def redhat_options():
    libdir = subprocess.check_output(["rpm", "--eval", "%{_lib}"], text=True).strip()
    options = [f"-DCMAKE_INSTALL_LIBDIR={libdir}"]
    # Fedora's libbfd.so can be a linker script for a static archive.
    # Link the DSO from the native binutils RPM with its matching headers.
    lib = Path("/usr") / libdir
    bfd = lib / "libbfd.so"
    if bfd.is_file():
        with bfd.open("rb") as stream:
            if stream.read(16).startswith(b"/* GNU ld script"):
                files = subprocess.check_output(["rpm", "-ql", "binutils"], text=True).splitlines()
                shared = [p for p in map(Path, files) if p.parent == lib and p.match("libbfd-*.so")]
                if len(shared) == 1:
                    options.extend([f"-DZ_BFD_LIBRARY={shared[0]}", "-DZ_BFD_INCLUDE_DIR=/usr/include",
                                    f"-DZ_LIBIBERTY_LIBRARY={lib / 'libiberty.a'}"])
    return options


def main():
    family = distro_family()
    selected = Path(sys.argv[1]).resolve()
    cache = {}
    for line in (selected / "CMakeCache.txt").read_text().splitlines():
        key, separator, value = line.partition("=")
        if separator and not key.startswith(("#", "//")):
            cache[key.partition(":")[0]] = value
    if cache.get("Z_CONFIG_TARGET") == "Windows":
        sys.exit("make pkg requires a native Linux configuration")

    tools = {"debian": ("cpack", "dpkg-deb", "dpkg-shlibdeps", "file"),
             "arch": ("makepkg", "fakeroot"), "redhat": ("cpack", "rpmbuild", "rpm")}
    for tool in tools[family]:
        if not shutil.which(tool):
            sys.exit(f"make pkg: install {tool} for {family} packaging")
    if family == "arch" and os.geteuid() == 0:
        sys.exit("make pkg: Arch makepkg requires an unprivileged user")

    build = selected / "pkg" / family
    print(f"Packaging {cache['Z_COMPONENTS']} for {family}", flush=True)
    # Use the native selection in a separate /usr Release build. Install paths
    # can be compiled into programs, so relocating a developer install is unsafe.
    args = ["cmake", "-S", ROOT, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_INSTALL_PREFIX=/usr", f"-DZ_PACKAGE_FAMILY={family}"]
    for key in ("CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER", "CMAKE_MAKE_PROGRAM",
                "CMAKE_TOOLCHAIN_FILE", "CMAKE_PREFIX_PATH", "Z_COMPONENTS", "Z_DISABLED_COMPONENTS",
                "Z_CPU_BASELINE", "Z_TLS_BROTLI", "Z_NET_FILTER", "Z_QUIC_QLOG",
                "Z_DEPENDENCY_PREFIX_PATH", "Z_DEPENDENCY_PKG_CONFIG_PATH", "Z_DEPENDENCY_PKG_CONFIG"):
        if key in cache:
            args.append(f"-D{key}={cache[key]}")
    if family == "debian":
        maintainer = os.environ.get("Z_DEBIAN_MAINTAINER") or (ROOT / "AUTHORS").read_text().splitlines()[0]
        args.append(f"-DZ_DEBIAN_MAINTAINER={maintainer}")
        args.append("-DZ_DEBIAN_PCRE_DEV_PACKAGE=" + os.environ.get("Z_DEBIAN_PCRE_DEV_PACKAGE", "libpcre3-dev"))
    elif family == "redhat":
        args.extend(redhat_options())
    else:
        args.append("-DCMAKE_INSTALL_LIBDIR=lib")
    subprocess.run(args, check=True)
    subprocess.run(["cmake", "--build", build, *sys.argv[2:]], check=True)

    output = ROOT / "packages"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as scratch:
        if family == "arch":
            env = dict(os.environ, PKGDEST=scratch, Z_PACKAGE_BUILD=str(build))
            subprocess.run(["makepkg", "--force"], cwd=build / "arch", env=env, check=True)
        else:
            subprocess.run(["cpack", "--config", build / "CPackConfig.cmake", "-B", scratch], check=True)
        for artifact in sorted(Path(scratch).iterdir()):
            if artifact.is_file():
                artifact.replace(output / artifact.name)
                print(output / artifact.name)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(error.returncode)
    except OSError as error:
        sys.exit(f"make pkg: {error}")
