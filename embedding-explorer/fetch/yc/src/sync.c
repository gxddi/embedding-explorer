#include <sqlite3.h>
#include <stdio.h>

#include "sync.h"

// Sync linked list of companies with the yc_companies table
int yc_sync_companies(Companies *companies) {

  sqlite3 *handle;

  // Open database
  if (sqlite3_open(EXPLORER_DB_PATH, &handle) != SQLITE_OK) {
    fprintf(stderr, "Initial open failed: %s\n", sqlite3_errmsg(handle));
    sqlite3_close(handle);
    return 1;
  }
  sqlite3_exec(handle, "PRAGMA journal_mode=WAL;", NULL, NULL, NULL);
  sqlite3_exec(handle, "PRAGMA busy_timeout=5000;", NULL, NULL, NULL);

  // One transaction, so thousands of rows are written to disk once
  const char *begin = "CREATE TABLE IF NOT EXISTS yc_companies ("
                      "  id INTEGER PRIMARY KEY," // YC's own
                      "  slug TEXT NOT NULL,"
                      "  name TEXT,"
                      "  tagline TEXT,"
                      "  description TEXT,"
                      "  batch TEXT,"
                      "  status TEXT,"
                      "  industry TEXT,"
                      "  vector BLOB"
                      ");"
                      "BEGIN IMMEDIATE;";

  // Every column in the SET is also in the WHERE, so a company that has not
  // changed is not written.
  const char *upsert =
      "INSERT INTO yc_companies (id, slug, name, tagline, description, batch, "
      "status, industry) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) "
      "ON CONFLICT(id) DO UPDATE SET slug = excluded.slug, "
      "name = excluded.name, tagline = excluded.tagline, "
      "description = excluded.description, batch = excluded.batch, "
      "status = excluded.status, industry = excluded.industry, "
      // Changed text clears the vector, so it is embedded again
      "vector = CASE WHEN tagline IS excluded.tagline "
      "AND description IS excluded.description THEN vector END "
      "WHERE slug IS NOT excluded.slug OR name IS NOT excluded.name "
      "OR tagline IS NOT excluded.tagline "
      "OR description IS NOT excluded.description "
      "OR batch IS NOT excluded.batch OR status IS NOT excluded.status "
      "OR industry IS NOT excluded.industry;";

  sqlite3_stmt *stmt = NULL;
  int result = 1;
  if (sqlite3_exec(handle, begin, NULL, NULL, NULL) == SQLITE_OK &&
      sqlite3_prepare_v2(handle, upsert, -1, &stmt, NULL) == SQLITE_OK) {
    result = 0;
  }

  // Iterate over the linked list, reusing the prepared statement per row.
  for (Companies *cur = companies; cur != NULL && !result; cur = cur->next) {
    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)cur->id);
    sqlite3_bind_text(stmt, 2, cur->slug, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, cur->name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, cur->tagline, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, cur->description, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 6, cur->batch, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 7, cur->status, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 8, cur->industry, -1, SQLITE_STATIC);

    result = sqlite3_step(stmt) != SQLITE_DONE;
    sqlite3_reset(stmt);
  }

  if (!result) {
    result = sqlite3_exec(handle, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK;
  }
  if (result) {
    fprintf(stderr, "yc_companies sync failed: %s\n", sqlite3_errmsg(handle));
  }

  // Closing without having reached COMMIT leaves the table as it was
  sqlite3_finalize(stmt);
  sqlite3_close(handle);
  return result;
}
