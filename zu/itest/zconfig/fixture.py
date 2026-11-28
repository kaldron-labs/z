"""Create a disposable source checkout and deterministic native probe tools."""
import os
from pathlib import Path
import shutil

src = Path(__file__).resolve().parents[3]


def native_checkout(root):
    root.mkdir()
    for directory in ("zu/src", "zfb/src", "bin", "home", "zdb_pq/ext/pguint128"):
        (root / directory).mkdir(parents=True)
    for file in ("zconfig", ".clang-sanitize-ignorelist"):
        shutil.copy2(src / file, root / file)
    (root / "configure.ac").touch()
    pguint128 = root / "zdb_pq/ext/pguint128/Makefile"
    pguint128.touch()
    (root / "postgres.h").touch()
    (root / "pgxs.mk").touch()
    (root / "FIX44.xml").touch()
    configure = root / "configure"
    configure.write_text(
        "#!/usr/bin/env python3\n"
        "import json, os, sys\n"
        "record = json.dumps(dict(args=sys.argv[1:], **{"
        "key: os.environ[key] for key in ('CC', 'CXX', 'CFLAGS', 'CXXFLAGS', 'LDFLAGS')}))\n"
        "if 'CONFIGURE_RECORD' in os.environ:\n"
        "    with open(os.environ['CONFIGURE_RECORD'], 'w') as stream:\n"
        "        print(record, file=stream)\n"
        "else: print(record)\n"
    )
    configure.chmod(0o755)
    compiler = """if [ -n "${COMPILER_REJECT-}" ] && [ "${1-}" != --version ]; then
  if grep -Fq "$COMPILER_REJECT"; then exit 1; fi
fi
while [ "$#" -gt 0 ]; do
  if [ "$1" = -o ]; then
    printf '#!/bin/sh\\nexit 0\\n' > "$2"
    chmod +x "$2"
    break
  fi
  shift
done
exit 0"""
    tools = {
        "uname": 'case "$1" in -s) echo Linux;; -m) echo "${FIXTURE_CPU:-x86_64}";; esac',
        "pkg-config": """
case "$1:$2" in
  --version:*|--exists:ck*|--exists:hwloc*|--exists:libcares|--exists:libcrypto*|--exists:libpcre|--exists:libpq*|--exists:sqlite3*)
    exit 0 ;;
  --cflags:*|--libs:*) exit 0 ;;
esac
exit 1""".replace('$2', '${2-}'),
        "pg_config": 'case "$1" in --pgxs) pwd -P | sed "s|$|/pgxs.mk|";; '
                     '--includedir-server) pwd -P;; esac',
        "autoreconf": 'printf "%s\\n" "$@" > autoreconf.args',
        "clang": compiler,
        "clang++": compiler,
        "g++": compiler,
        "gcc": compiler,
    }
    for tool, body in tools.items():
        path = root / "bin" / tool
        path.write_text("#!/bin/sh\n" + body + "\n")
        path.chmod(0o755)
    env = dict(PATH=f"{root / 'bin'}:{os.defpath}", HOME=str(root / "home"),
               QUICKFIX_DICT=str(root / "FIX44.xml"))

    return env
