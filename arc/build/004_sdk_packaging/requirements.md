# Build and installer requirements

## Checkout and update

- Both installers clone when the destination is absent. For an existing Z Git checkout, pull from its configured upstream using `git pull --ff-only --no-rebase`, then configure. Reject destinations that do not contain a Z checkout and stop if Git cannot update it.
- After native Linux setup succeeds, Make entry points in the checkout use that build without a separate configuration step. An explicit `Z_BUILD_DIR` takes precedence.

## Dependency setup on Linux and Windows

- The shell and PowerShell installers and configuration scripts must detect terminal input and honor `--non-interactive`. Unattended runs use command-line values and defaults without showing setup menus. They still reuse compatible dependencies and install missing required dependencies in the selected scope.
- All four entry points accept `--scope local|user|system`. With no scope supplied, interactive runs offer the scope menu with `local` highlighted, and unattended runs use `local`.
- On Linux, for a missing dependency with an available distro package, interactive setup in local or user scope offers a per-dependency system install through `sudo`.
- On Windows, offer `user` and `system` for each missing tool when WinGet can install it in those scopes. Offer checkout-local installation by default when the setup scope is `local`. Keep the selected setup scope for other dependencies.
- Install standard dependencies in the selected scope. For system installs, use the Linux distribution package manager through `sudo` or WinGet with `--scope machine` on Windows. Setup may use a checkout-local package or archive if the dependency has no matching package for the requested scope. Report installation failures and exit nonzero. A permission error or failed package installation must stop setup.

## Interactive prompts

- On Linux and Windows, display a brief one-line description beside each Components option. Show `all` as option 1 and highlight it by default. Unattended configuration also defaults to `all` when no components are specified.
- On Linux and Windows, show two Profile options with one-line descriptions. Default to `consumer`, which builds production libraries and applications. The `contributor` option also enables unit, integration, and interoperability tests, examples, and benchmarks for the selected components.
- On Linux, `zconfig.sh` must show one inline numbered menu at a time, with a visible highlight on the current choice. The menu must work before build dependencies are installed. Use Shellect as the POSIX-shell code reference for key input, escape-sequence decoding, and menu redraws. Use Gum as the visual reference for spacing and the highlighted choice. [Shellect](https://github.com/huijunchen9260/shellect) · [Gum](https://github.com/charmbracelet/gum#choose)
- A displayed digit selects its choice immediately. On yes/no prompts, pressing `y` or `n` in either case selects immediately. Down or Tab moves forward, Up or Shift-Tab moves back, and Enter accepts the highlighted choice. On terminals that cannot support the interactive menu, provide a numbered line prompt with the same default and indicate that Enter is required.
- `zinstall.sh` owns the `curl … | sh` entry point. When a controlling terminal is available for interactive use, open `/dev/tty` separately for the checkout directory prompt so the shell can keep reading the script from stdin. At handoff, connect the checkout-local `zconfig.sh` to the terminal so it can apply its own interactivity check. Use `rustup-init.sh` as the code reference for terminal access from a piped shell script. [Rustup installer](https://github.com/rust-lang/rustup/blob/main/rustup-init.sh)
- Implement and test the POSIX-shell menu on Linux. Native MSYS2 implementation and testing are deferred.

See the [installation guide](../../../README.md#installation) and [configuration scope reference](../006_configuration_script/zconfig.md) for usage.
