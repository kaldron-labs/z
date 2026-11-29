cmake_minimum_required(VERSION 3.25)
project(ZWindowsStorageDependencies LANGUAGES C)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SQLite REQUIRED IMPORTED_TARGET sqlite3>=3.37.0)
pkg_check_modules(Libpq REQUIRED IMPORTED_TARGET libpq>=16)

add_executable(storage storage.c)
target_link_libraries(storage PRIVATE PkgConfig::SQLite PkgConfig::Libpq)
enable_testing()
add_test(NAME storage COMMAND storage)
