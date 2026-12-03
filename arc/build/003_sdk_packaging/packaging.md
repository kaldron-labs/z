I recommend **keeping one repository and one release version, with three supported ways to use it: an installable SDK, a source release, and a contributor environment.** Make dependency selection part of the build, so users install only what their chosen components require.

The repository already has useful module boundaries and a good [dependency inventory](/home/ubuntu/src/z/DEPENDENCIES.md). The main work is turning those boundaries into a reliable installation experience, backed by a build that can switch configurations and rebuild a selected module with its library dependencies.

1. **Migrate to CMake with Ninja before completing the packaging work.**

   Use one target dependency graph across the repository. Building a library must
   rebuild its required libraries automatically, without building their tests.
   The current recursive Makefiles do not provide that behavior: building a module
   traverses unrelated test roles, while building just its `src` directory can
   leave dependency libraries stale.

   | Option | Configuration switching and selective builds | Assessment for Z |
   |---|---|---|
   | CMake + Ninja | Presets, separate build trees, transitive target dependencies | Recommended; the build targets also supply the installed CMake SDK interface |
   | Meson + Ninja | Separate build trees, target-specific compilation, test suites and TAP support | Strong alternative with a simpler build language, but an additional installed CMake interface to maintain |
   | Bazel | Configured targets and explicit dependency graph | Reconsider if remote caching/execution becomes a primary requirement; greater toolchain and SDK packaging work for this migration |
   | Autotools | Separate build trees are possible; this recursive build needs restructuring | Feasible, but does not provide enough benefit to justify retaining it for this work |

   See the official [CMake preset](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html),
   [CMake target](https://cmake.org/cmake/help/latest/manual/cmake-buildsystem.7.html),
   [Meson command](https://mesonbuild.com/Commands.html),
   [Meson testing](https://mesonbuild.com/Unit-tests.html), and
   [Bazel build](https://bazel.build/run/build) documentation. The recommendation
   reflects Z's installed-library and contributor requirements.

   Keep release, debug, sanitizer, and compiler configurations in separate
   directories selected by checked-in presets. Start with single-configuration
   Ninja builds. Switching back to an existing preset should reuse its objects;
   switching compilers or instrumentation must not overwrite another build.

   Proposed workflow after migration:

   ```sh
   cmake --preset gcc-release -DZ_COMPONENTS=http
   cmake --build --preset gcc-release --target Zhttp -j8
   cmake --preset clang-asan -DZ_COMPONENTS=http -DZ_TEST_MODULES=zhttp
   cmake --build --preset clang-asan --target zhttp-unit-tests -j8
   ctest --preset clang-asan -L '^zhttp-unit$' --output-on-failure
   cmake --build --preset gcc-release --target Zhttp -j8
   ```

   These presets and targets are proposed, not existing commands. The HTTP test
   target must build HTTP tests and their library dependencies, without building
   dependency tests. CTest execution follows an explicit test build; CTest does
   not ordinarily build the executables itself. Preserve TAP validation through
   `prove` or an adapter, not process exit status alone.

   Prove this workflow from foundation through HTTP, including an installed
   consumer and the difficult platform/generation cases, before converting all
   modules. Keep Autotools only during parity validation, then remove it and
   update repository build guidance; do not maintain two permanent build systems.

2. **Separate the consumer build from development and testing.**

   Today, module builds commonly traverse `src test itest example interop`. There is also a concrete dependency leak: [REST interoperability](/home/ubuntu/src/z/zrest/interop/Makefile.am:5) builds Go peers automatically whenever Go is installed. That can introduce package downloads into an ordinary build.

   I would introduce explicit build profiles:

   | Profile | Available build targets | Additional dependencies |
   |---|---|---|
   | Consumer | Selected libraries, headers, production tools | Their production dependencies |
   | Contributor | Consumer build plus unit tests and selected examples | Basic test tools |
   | Integration | Selected integration suites and services | Python, databases, D-Bus, etc., as needed |
   | Interoperability | Explicit external peer suites | Go, .NET, QuickFIX, Docker, protocol tools |
   | Benchmark | Selected performance harnesses | Only their comparison and measurement tools |

   Profiles select available build roles; explicit targets select what to build. Keep tests and other nonproduction targets out of the default build, including in contributor configurations. Default to the consumer profile. Keep tests public and in the source release, but build them through explicit targets. Installing an unrelated tool on the machine should never change the default build.

3. **Offer a few component bundles with automatic dependency resolution.**

   Start with foundation, networking, data/storage, and optional applications/GUI. These can be package-manager components or metapackages; they need not become separate repositories or independently versioned projects.

   Keep configuration selection separate from build-target selection. A proposed `Z_COMPONENTS` option selects modules/bundles and their library dependency closure before external dependency discovery. `Z_TEST_MODULES` independently selects unit-test modules; selecting HTTP tests must not select tests for its dependency libraries. Selecting a component should enable its Z dependencies and check only the external libraries it needs. Currently, [configure.ac](/home/ubuntu/src/z/configure.ac:168) requires zpicotls and OpenSSL even for someone interested only in foundation libraries.

   Make GTK and PostgreSQL opt-in consistently in CMake options and presets; component selection must not depend on what happens to be installed. Their defaults currently differ between direct `configure` and [z.config](/home/ubuntu/src/z/z.config:34).

4. **Package the difficult dependencies yourself.**

   The biggest onboarding obstacles are the custom dependencies and toolchain requirements:

   - Publish **zpicotls** releases and packages alongside Z, with exact tested revisions, checksums, and its required backends.
   - Provide a supported BFD/libiberty package or build recipe. Consider making rich backtrace symbolization optional, but account for [public inline demangling](/home/ubuntu/src/z/zm/src/ZmDemangle.hh:35), which also uses libiberty.
   - Supply OpenSSL ≥3.5 through the supported package environment where the system version is insufficient.
   - State tested compiler versions and required language features. “Supports C++23” alone is insufficient for this codebase.

   Use system packages for ordinary dependencies when suitable. Put exceptional dependencies in a versioned prefix or package-manager cache. Provide one explicit dependency-setup command with pinned inputs; subsequent configure/build steps should work offline.

5. **Make linking an installed Z component straightforward.**

   Publish complete pkg-config metadata and export the actual CMake library targets for installed consumers. Keep public compile/link requirements on those targets so the build and installed SDK agree. Implement relocatable package configuration with component-aware dependency discovery. [CMake importing and exporting guide](https://cmake.org/cmake/help/latest/guide/importing-exporting/index.html).

   The intended downstream interface could be:

   ```cmake
   find_package(ZFramework CONFIG REQUIRED COMPONENTS http)
   target_link_libraries(myapp PRIVATE Z::http)
   ```

   This needs more than library names. Public headers require version definitions, dependency include paths, and sometimes transitive link dependencies. For example, [ZuLib.hh](/home/ubuntu/src/z/zu/src/ZuLib.hh:15) requires three version macros, while the existing [Zgrpc.pc.in](/home/ubuntu/src/z/zgrpc/src/Zgrpc.pc.in:11) does not export them.

   Test every package using a small application built **outside the repository**, against the installed files only.

6. **Publish three release artifacts.**

   | Artifact | Purpose |
   |---|---|
   | `zframework-<version>.tar.xz` | Complete source distribution with CMake inputs, presets, build helpers, documentation, examples, and optional tests |
   | Native SDK packages | Headers, shared libraries, tools, and dependency metadata for explicitly supported platforms |
   | Versioned development images | Ready-to-use compiler and dependencies, with separate additions for expensive test suites |

   For the first release, support one Linux distribution/toolchain combination well and provide an MSYS2/MinGW recipe. Expand the binary matrix as CI validates it. Label CPU baseline, compiler/runtime compatibility, and enabled features; avoid presenting one Linux archive as universally portable.

   For C++ dependency-manager integration, start with **Conan 2** recipes for Z and its custom dependencies. Use CMake for the Z recipe and the appropriate upstream build backend for each dependency; validate recipe APIs during implementation. Add other ecosystems when there is demand.

7. **Make release validation exercise the download experience.**

   CI should build the actual source tarball in a clean environment, stage installation with `DESTDIR`, and compile/run external consumers. Verify that the consumer build succeeds without Go, Python fixture packages, .NET, Docker, or external protocol implementations.

   Replace the proposed `make distcheck` workflow with an explicit release pipeline: create the source archive, extract it into a read-only source tree, configure a separate build directory, build selected targets, run selected TAP-aware CTest suites, stage installation, and build/run external consumers. Check cleanup and native-package uninstall behavior separately. CMake does not automatically supply Automake’s distribution checks. Also verify release → ASan HTTP tests → release switching without cleaning, compiling dependency tests, or rebuilding unchanged release objects.

   Two release details also need attention: use a public package name such as `zframework` to avoid confusion with compression zlib, and reconcile the MIT [LICENSE](/home/ubuntu/src/z/LICENSE) with the LGPL text in [COPYING](/home/ubuntu/src/z/COPYING), preserving any applicable third-party notices.

I would implement this in order: **CMake/Ninja pilot and configuration-switching proof → full migration with consumer-only defaults and component selection → complete install metadata and external consumer tests → pinned dependency recipes and source releases → binary packages and contributor images**. That sequence improves the first-use experience before multiplying the number of distribution formats to maintain.
