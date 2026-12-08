# Preserve staged header timestamps

CMake stages source headers into the build tree's `include/zof` directory.
Linux creates symlinks for missing headers where the filesystem supports
them. Windows uses CMake's timestamp-preserving copy operation because Ninja
can read a Windows symlink's own timestamp. The same copy operation covers a
failed link on Linux. For existing copies, CMake retains identical content
and timestamps and refreshes the timestamp on a content change. Ninja asks
CMake to restore missing staged headers before checking dependent targets.
[Header staging](../../../cmake/ZTargets.cmake)

An isolated Linux Clang Debug build of Zu did no work after reconfiguration
and after Ninja restored a missing staged header. A native Windows CMake and
Ninja fixture checked the source timestamp on a new copy, verified that
restoring a missing copy skipped its dependent target, and confirmed that a
header edit rebuilt the dependent target.
