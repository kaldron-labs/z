#include <stdio.h>

#include <libpq-fe.h>
#include <sqlite3.h>

int main(void)
{
  int sqlite = sqlite3_libversion_number();
  int postgres = PQlibVersion();
  printf("SQLite %d, PostgreSQL libpq %d\n", sqlite, postgres);
  return sqlite >= 3037000 && postgres >= 160000 ? 0 : 1;
}
