import os
from pathlib import Path
import shlex

from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.files import check_sha256, copy
from conan.tools.gnu import AutotoolsToolchain


class ZDependency(ConanFile):
    settings = "os", "arch", "compiler", "build_type"
    package_type = "shared-library"

    def _pin(self):
        dependency = str(self.name).removeprefix("z-")
        if dependency not in ("pcre", "binutils", "openssl") or self.name != f"z-{dependency}":
            raise ConanInvalidConfiguration("Use z-pcre, z-binutils, or z-openssl")
        lock = Path(self.recipe_folder) / "linux-source.lock"
        if not lock.is_file():
            lock = Path(self.recipe_folder) / "../../dependencies/linux-source.lock"
        for line in lock.read_text().splitlines():
            if line.startswith(dependency + "|"):
                _, version, url, checksum, _ = line.split("|", 4)
                return dependency, version, url, checksum
        raise ConanInvalidConfiguration(f"Missing source pin for {dependency}")

    def set_version(self):
        _, version, _, _ = self._pin()
        if self.version and self.version != version:
            raise ConanInvalidConfiguration(f"Expected the locked version {version}")
        self.version = version

    def export(self):
        root = Path(self.recipe_folder).parents[2]
        copy(self, "linux-source.lock", root / "packaging/dependencies", self.export_folder)

    def export_sources(self):
        dependency, _, url, checksum = self._pin()
        root = Path(self.recipe_folder).parents[2]
        cache = os.environ.get("Z_CONAN_DEPENDENCY_CACHE")
        if not cache:
            raise ConanInvalidConfiguration("Set Z_CONAN_DEPENDENCY_CACHE to the verified setup-deps cache")
        archive = Path(cache) / f"{dependency}-{checksum}-{url.rsplit('/', 1)[-1]}"
        check_sha256(self, archive, checksum)
        copy(self, archive.name, archive.parent, Path(self.export_sources_folder) / "cache")
        for directory, file in (("scripts", "setup-linux-sources"),
                                ("packaging/dependencies", "linux-source.lock")):
            copy(self, file, root / directory, Path(self.export_sources_folder) / directory)

    def validate(self):
        if self.settings.os != "Linux" or self.settings_build.os != "Linux" or (
            self.settings.arch != self.settings_build.arch
        ):
            raise ConanInvalidConfiguration("The pinned Linux source recipes require a native Linux build")

    def generate(self):
        AutotoolsToolchain(self).generate()

    def build(self):
        dependency, _, _, _ = self._pin()
        source = Path(self.source_folder)
        prefix = Path(self.build_folder) / "sdk"
        jobs = self.conf.get("tools.build:jobs", default=1, check_type=int)
        self.run(shlex.join([
            "sh", os.fspath(source / "scripts/setup-linux-sources"), "build",
            "--cache", os.fspath(source / "cache"), "--prefix", os.fspath(prefix),
            "--jobs", str(jobs), dependency,
        ]))

    def package(self):
        sdk = Path(self.build_folder) / "sdk"
        for directory in ("include", "lib", "lib64", "share/licenses"):
            path = sdk / directory
            if path.exists():
                installed = "lib" if directory == "lib64" else directory
                copy(self, "*", path, Path(self.package_folder) / installed,
                     excludes=("*.la", "pkgconfig/*"))

    def package_info(self):
        dependency, _, _, _ = self._pin()
        if dependency == "pcre":
            self.cpp_info.libs = ["pcre"]
            self.cpp_info.set_property("pkg_config_name", "libpcre")
        elif dependency == "binutils":
            self.cpp_info.components["bfd"].libs = ["bfd"]
            self.cpp_info.components["iberty"].libs = ["iberty"]
        else:
            self.cpp_info.set_property("cmake_file_name", "OpenSSL")
            for name in ("Crypto", "SSL"):
                lib = self.cpp_info.components[name]
                lib.libs = [name.lower()]
                lib.set_property("cmake_target_name", f"OpenSSL::{name}")
                lib.set_property("pkg_config_name", f"lib{name.lower()}")
            self.cpp_info.components["SSL"].requires = ["Crypto"]
