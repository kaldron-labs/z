"""Select a Python virtual environment and provision the requested packages."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys


WINDOWS = os.name == "nt"
SCRIPTS = "Scripts" if WINDOWS else "bin"
EXECUTABLE = "python.exe" if WINDOWS else "python3"
LOCAL_VENV = Path(__file__).resolve().parent.parent / "deps" / "python"


def interpreter(venv):
    candidate = venv / SCRIPTS / EXECUTABLE
    if (venv / "pyvenv.cfg").is_file() and candidate.is_file():
        return candidate


def user_interpreter():
    home = Path.home().resolve()
    for entry in os.get_exec_path():
        directory = Path(entry.strip('"')).resolve()
        if directory.name.lower() != SCRIPTS.lower():
            continue
        root = directory.parent
        try:
            root.relative_to(home)
        except ValueError:
            continue
        if root == LOCAL_VENV:
            continue
        candidate = interpreter(root)
        if candidate:
            return candidate


def select(scope):
    local = interpreter(LOCAL_VENV)
    user = user_interpreter()
    return (local or user) if scope == "local" else (user or local)


def install(scope, packages):
    candidate = user_interpreter() if scope != "local" else None
    if candidate is None:
        candidate = interpreter(LOCAL_VENV)
        if candidate is None or subprocess.run(
            [str(candidate), "-m", "pip", "--version"], capture_output=True
        ).returncode:
            was_absent = not LOCAL_VENV.exists()
            created = subprocess.run([sys.executable, "-m", "venv", str(LOCAL_VENV)], stdout=sys.stderr)
            candidate = interpreter(LOCAL_VENV)
            if created.returncode or candidate is None:
                if was_absent and LOCAL_VENV.is_dir():
                    shutil.rmtree(LOCAL_VENV)
                return 2

    check = "import " + ", ".join(packages)
    if "tomli" in packages:
        check += "\ntomli.loads('text = {\\n time = 12:34,\\n}')"
    if subprocess.run([str(candidate), "-I", "-c", check], capture_output=True).returncode:
        subprocess.run(
            [str(candidate), "-m", "pip", "--isolated", "install",
             "--disable-pip-version-check", *packages],
            check=True, stdout=sys.stderr,
        )
    print(candidate)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scope", choices=("system", "user", "local"), default="local")
    parser.add_argument("--select", action="store_true")
    parser.add_argument("packages", nargs="*")
    args = parser.parse_args()
    if args.select:
        candidate = select(args.scope)
        if candidate:
            print(candidate)
        return 0
    if not args.packages or any(package not in ("cryptography", "tomli") for package in args.packages):
        parser.error("choose at least one supported Python package (cryptography, tomli)")
    try:
        return install(args.scope, args.packages)
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"Cannot provision Python packages: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
