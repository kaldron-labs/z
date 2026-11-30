import os
from pathlib import Path
import subprocess

from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.build import check_min_cppstd
from conan.tools.cmake import CMake, CMakeToolchain, cmake_layout
from conan.tools.files import copy, unzip
from conan.tools.gnu import PkgConfigDeps


class ZFramework(ConanFile):
    name = "zframework"
    license = (
        "MIT, BSD-3-Clause, Apache-2.0, "
        "GPL-3.0-or-later WITH GCC-exception-3.1, LicenseRef-IBM-HRL"
    )
    package_type = "shared-library"
    settings = "os", "arch", "compiler", "build_type"
    options = {
        "components": ["ANY"],
        "cpu_baseline": ["ANY"],
        "tls_brotli": [True, False],
        "pcre_provider": ["conan", "system"],
        "binutils_provider": ["conan", "system"],
        "openssl_provider": ["conan", "system"],
    }
    default_options = {
        "components": "foundation",
        "cpu_baseline": "",
        "tls_brotli": False,
        "pcre_provider": "conan",
        "binutils_provider": "system",
        "openssl_provider": "system",
    }

    def set_version(self):
        if not self.version:
            self.version = (Path(self.recipe_folder) / "../../../VERSION").read_text().strip()

    def export(self):
        root = Path(self.recipe_folder).parents[2]
        for name in ("ResolveBuild.cmake", "ZComponents.cmake", "ZDependencies.cmake", "ZTests.cmake"):
            copy(self, name, root / "cmake", Path(self.export_folder) / "cmake")
        copy(self, "linux-source.lock", root / "packaging/dependencies", self.export_folder)

    def export_sources(self):
        archive = os.environ.get("Z_CONAN_SOURCE_ARCHIVE")
        if not archive:
            raise ConanInvalidConfiguration("Set Z_CONAN_SOURCE_ARCHIVE to the Z source archive")
        archive = Path(archive)
        if not archive.is_file() or archive.name != f"zframework-{self.version}.tar.xz":
            raise ConanInvalidConfiguration(f"Expected zframework-{self.version}.tar.xz")
        copy(self, archive.name, archive.parent, self.export_sources_folder)

    def source(self):
        unzip(self, f"zframework-{self.version}.tar.xz", strip_root=True)

    def layout(self):
        cmake_layout(self, generator="Ninja")

    def config_options(self):
        if self.settings.os == "Windows":
            # The native Windows frontend provisions the standalone UCRT SDK.
            self.options.rm_safe("pcre_provider")
            self.options.rm_safe("binutils_provider")
            self.options.rm_safe("openssl_provider")

    def requirements(self):
        resolver = Path(self.recipe_folder) / "cmake/ResolveBuild.cmake"
        command = [
            "cmake", f"-DCMAKE_SYSTEM_NAME={self.settings.os}",
            f"-DZ_COMPONENTS={self.options.components}",
            f"-DZ_TLS_BROTLI={self.options.tls_brotli}", "-P", os.fspath(resolver),
        ]
        result = subprocess.run(command, capture_output=True, text=True)
        if result.returncode:
            raise ConanInvalidConfiguration(result.stderr.strip())
        needs = result.stdout.strip().split(";")
        pins = (Path(self.recipe_folder) / "linux-source.lock").read_text().splitlines()
        for pin in pins:
            if pin.startswith("#"):
                continue
            dependency, version, *_ = pin.split("|")
            if dependency in needs and self.options.get_safe(f"{dependency}_provider") == "conan":
                self.requires(f"z-{dependency}/{version}", transitive_headers=True, transitive_libs=True)

    def validate(self):
        if self.settings.os not in ("Linux", "Windows") or self.settings.compiler not in ("gcc", "clang"):
            raise ConanInvalidConfiguration("Z needs GCC or Clang on Linux or MinGW-w64")
        check_min_cppstd(self, 23)

    def generate(self):
        PkgConfigDeps(self).generate()
        toolchain = CMakeToolchain(self, generator="Ninja")
        toolchain.variables.update({
            "Z_COMPONENTS": str(self.options.components),
            "Z_CPU_BASELINE": str(self.options.cpu_baseline),
            "Z_TLS_BROTLI": bool(self.options.tls_brotli),
            "Z_BUILD_PROFILE": "consumer",
            "CMAKE_INSTALL_LIBDIR": "lib",
        })
        if "z-binutils" in self.dependencies.host:
            package = Path(self.dependencies["z-binutils"].package_folder)
            toolchain.variables["Z_BFD_LIBRARY"] = (package / "lib/libbfd.so").as_posix()
            toolchain.variables["Z_LIBIBERTY_LIBRARY"] = (package / "lib/libiberty.a").as_posix()
            toolchain.variables["Z_BFD_INCLUDE_DIR"] = (package / "include").as_posix()
        if "z-openssl" in self.dependencies.host:
            toolchain.variables["OPENSSL_ROOT_DIR"] = Path(
                self.dependencies["z-openssl"].package_folder
            ).as_posix()
        toolchain.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        CMake(self).install()
        package = Path(self.package_folder)
        licenses = package / "licenses"
        copy(self, "LICENSE", self.source_folder, licenses)
        for directory in (package / "share/doc").glob("libzframework-*"):
            if directory.is_dir():
                copy(self, "*", directory, licenses / directory.name)

    def package_info(self):
        self.cpp_info.set_property("cmake_find_mode", "none")
        self.cpp_info.builddirs = ["lib/cmake/ZFramework"]
        metadata = Path(self.package_folder) / "lib/cmake/ZFramework/ZFrameworkLibraries.tsv"
        for line in metadata.read_text().splitlines():
            component, library, dependencies = line.split("\t")
            info = self.cpp_info.components[component]
            info.libs = [library]
            info.includedirs = ["include", "include/zlib"]
            info.builddirs = self.cpp_info.builddirs
            info.requires = dependencies.split(",") if dependencies else []
            info.set_property("cmake_target_name", f"Z::{component}")
            info.set_property("pkg_config_name", library)
            if component == "u":
                if self.settings.build_type == "Debug":
                    info.defines.append("ZDEBUG")
                if self.settings.os == "Windows":
                    info.defines.append("UNICODE")
