import os


def main():
    suffixes = (".h", ".hh", ".c", ".cc", ".fbs", ".sql")
    for directory, _, files in os.walk("."):
        for name in files:
            if name.endswith(suffixes):
                path = os.path.join(directory, name)
                if not os.path.islink(path) and os.path.isfile(path):
                    print(path)


if __name__ == "__main__":
    main()
