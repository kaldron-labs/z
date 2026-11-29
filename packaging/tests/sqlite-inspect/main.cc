//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// This code is licensed by the MIT license (see LICENSE for details)

#include <stdio.h>
#include <string.h>
#include <sqlite3.h>

static int verify(void *result, int columns, char **values, char **)
{
  *static_cast<bool *>(result) = columns == 1 && values[0] && !strcmp(values[0], "1");
  return 0;
}

int main(int argc, char **argv)
{
  if (argc != 2) return 1;

  sqlite3 *db = nullptr;
  char *error = nullptr;
  bool verified = false;
  int rc = sqlite3_open(":memory:", &db);
  if (rc == SQLITE_OK) rc = sqlite3_enable_load_extension(db, 1);
  if (rc == SQLITE_OK)
    rc = sqlite3_load_extension(db, argv[1], "sqlite3_zdbslinspect_init", &error);
  if (rc == SQLITE_OK)
    rc = sqlite3_exec(db, "SELECT CAST(zdbsl_float(X'C045000000000000') AS REAL) = 42.0",
      verify, &verified, &error);
  if (rc != SQLITE_OK) fprintf(stderr, "%s\n", error ? error : sqlite3_errstr(rc));
  sqlite3_free(error);
  sqlite3_close(db);
  return rc == SQLITE_OK && verified ? 0 : 2;
}
