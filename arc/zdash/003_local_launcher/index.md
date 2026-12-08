# Disposable local dashboard launcher

[`scripts/zdash-local`](../../../scripts/zdash-local) launches the SQLite-backed
identity daemon, telemetry hub and agent, and GTK dashboard from an existing
Linux CMake build. It reuses the [Zum WebAuthn fixture](../../../zum/itest/zumhttp.py)
to bootstrap a temporary passkey and complete the dashboard's native OAuth flow.
The launcher scopes runtime files and telemetry rings to one run and removes
them during shutdown. The dashboard reads GTK theme settings from the desktop
user's usual locations and uses the temporary run directory for its Vault,
cache, and state. [Usage](../../../scripts/README.md#local-dashboard)

Verification covered SQLite bootstrap, hub admission of the agent, and
automatic OAuth sign-in in a clean Clang Debug build. SIGTERM removed the
temporary run directory and telemetry rings. The existing GTK fixture rendered
telemetry under Xvfb with the launcher's desktop environment, and a native
GTK settings probe confirmed that the launcher reads the configured theme.
