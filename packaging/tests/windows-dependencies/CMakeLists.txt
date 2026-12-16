cmake_minimum_required(VERSION 3.25)
project(ZWindowsDependencies LANGUAGES C)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SQLite REQUIRED IMPORTED_TARGET sqlite3>=3.37.0)
pkg_check_modules(Libpq REQUIRED IMPORTED_TARGET libpq>=16)
pkg_check_modules(Gtk REQUIRED IMPORTED_TARGET gtk+-3.0>=3.24.0)
pkg_check_modules(Zstd REQUIRED IMPORTED_TARGET libzstd)

add_executable(dependencies dependencies.c)
target_link_libraries(dependencies PRIVATE PkgConfig::SQLite PkgConfig::Libpq PkgConfig::Gtk PkgConfig::Zstd)
enable_testing()
add_test(NAME dependencies COMMAND dependencies)
