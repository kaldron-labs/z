# Secret Service interoperability

`ztlsvaultinterop` exercises `Ztls::Vault` against GNOME Keyring's Secret
Service implementation. It starts a private session bus and a daemon with a
temporary `HOME` and XDG directories, unlocks with an empty test password,
and exercises both `KeyRing + Direct` and `KeyRing + Indirect`, including
`Auto + Indirect` recovery. It removes the temporary files after shutting down
the daemon and does not use the desktop keyring. The test uses `gdbus` to
wait for GNOME Keyring to register on the private bus. The TAP test skips when
`dbus-daemon`, `gdbus`, or `gnome-keyring-daemon` is unavailable.

On Linux, select `-DZ_INTEROP_MODULES=ztls`, build `ztls-interop-tests`, and run
the `ztls-interop` CTest label. Build the separate `ztlsageinterop` target
when running age-format interoperability checks.
