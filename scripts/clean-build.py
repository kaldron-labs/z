#!/usr/bin/env python3
"""Remove intermediates and test output from the selected Z Ninja build."""

import os
from pathlib import Path
import shutil
import sys


def remove(path):
    if not path.is_symlink() and path.is_dir():
        shutil.rmtree(path)
    else:
        path.unlink(missing_ok=True)


def clean(build):
    source = Path(__file__).resolve().parents[1]
    if build == source or build in source.parents:
        sys.exit(f"make clean: refusing to clean a source directory or its ancestor: {build}")

    # A cache copied or symlinked from another directory does not own this tree.
    cache = (build / "CMakeCache.txt").read_text().splitlines()
    recorded = next((s.split("=", 1)[1] for s in cache if s.startswith("CMAKE_CACHEFILE_DIR:INTERNAL=")), "")
    if not recorded or Path(recorded).resolve() != build:
        sys.exit(f"make clean: CMake cache does not belong to {build}")

    # Keep linked binaries, generated SDK files and CMake configuration.
    # Inactive test targets can still have object files after a production build.
    intermediate = (".o", ".obj", ".d", ".rsp", ".gcno", ".gcda", ".dwo",
                    ".pch", ".gch", ".pcm", ".ddi", ".modmap", ".i", ".ii", ".s")
    for directory, children, files in os.walk(build):
        path = Path(directory)
        if path == build:
            children[:] = [name for name in children if name == "CMakeFiles" or
                           (source / name / "src" / "CMakeLists.txt").is_file()]
        elif "CMakeCache.txt" in files:
            children.clear()
            continue
        if path.name == "CMakeFiles":
            children[:] = [name for name in children if name.endswith(".dir")]
        if "CMakeFiles" in path.relative_to(build).parts:
            for name in files:
                if name.endswith(intermediate):
                    (path / name).unlink()

    # PGXS compiles and runs regression tests in its staged extension sources.
    for extension in ("libz", "pguint128"):
        stage = build / "zdb_pq" / "ext" / extension
        if stage.resolve() != stage or not (stage / "Makefile").is_file():
            continue
        for item in stage.iterdir():
            if item.is_file() and (item.suffix in (".o", ".d") or
                                   item.name in ("regression.diffs", "regression.out")):
                item.unlink()
        for name in ("results", "tmp_check", "log"):
            remove(stage / name)

    # CMake writes the NuGet lock file here at configure time.
    dotnet_obj = build / "zgrpc/interop/dotnet-peer/dotnet/obj"
    if dotnet_obj.resolve() == dotnet_obj and dotnet_obj.is_dir():
        for item in dotnet_obj.iterdir():
            if item.name != "packages.lock.json":
                remove(item)

    for name in ("logs", "Testing"):
        remove(build / name)
    for name in (".ninja_log", ".ninja_deps"):
        (build / name).unlink(missing_ok=True)


if __name__ == "__main__":
    clean(Path(sys.argv[1]).resolve())
