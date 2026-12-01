import os


def main():
    suffixes = (".h", ".hh", ".c", ".cc", ".fbs", ".sql")
    excluded_dirs = {"build", "review_context"}
    for directory, subdirs, files in os.walk("."):
        subdirs[:] = [name for name in subdirs if name not in excluded_dirs]
        for name in files:
            if name.endswith(suffixes):
                path = os.path.join(directory, name)
                if not os.path.islink(path) and os.path.isfile(path):
                    print(path)


if __name__ == "__main__":
    main()
