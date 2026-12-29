#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sync.h"

/*
 * Get company name from article title, ex: Block (company) -> Block
 */
static char *name_of(const char *article) {
  const char *bracket = strstr(article, " (");
  return bracket != NULL ? strndup(article, (size_t)(bracket - article))
                         : strdup(article);
}

// Sync linked list of companies with the sp500_companies table
int wp_sync_companies(Companies *companies) {

  // Don't empty the table if the page couldn't be parsed
  if (companies == NULL) {
    fprintf(stderr, "wp_sync_companies: no companies found\n");
    return 1;
  }

  sqlite3 *handle;

  // Open database
  if (sqlite3_open(EXPLORER_DB_PATH, &handle) != SQLITE_OK) {
    fprintf(stderr, "Initial open failed: %s\n", sqlite3_errmsg(handle));
    sqlite3_close(handle);
    return 1;
  }
  sqlite3_exec(handle, "PRAGMA journal_mode=WAL;", NULL, NULL, NULL);
  sqlite3_exec(handle, "PRAGMA busy_timeout=5000;", NULL, NULL, NULL);

  // Create table if it doesn't exist, begin transaction and unlist everyone
  const char *begin = "CREATE TABLE IF NOT EXISTS sp500_companies ("
                      "  id INTEGER PRIMARY KEY,"
                      "  article TEXT NOT NULL UNIQUE,"
                      "  name TEXT,"
                      "  desc TEXT," // article introduction
                      "  symbol TEXT,"
                      "  sector TEXT,"
                      "  industry TEXT,"
                      "  headquarters TEXT,"
                      "  founded TEXT,"
                      "  listed INTEGER,"
                      "  vector BLOB"
                      ");"
                      "BEGIN IMMEDIATE;"
                      "UPDATE sp500_companies SET listed = 0;";
  // Insert or update company and list it
  const char *upsert =
      "INSERT INTO sp500_companies (article, name, desc, symbol, sector, "
      "industry, headquarters, founded, listed) "
      "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, 1) "
      "ON CONFLICT(article) DO UPDATE SET name = excluded.name, "
      "desc = excluded.desc, symbol = excluded.symbol, "
      "sector = excluded.sector, industry = excluded.industry, "
      "headquarters = excluded.headquarters, founded = excluded.founded, "
      "listed = 1, "
      // Clear vector if desc changed, sync.hpp embeds it again
      "vector = CASE WHEN desc IS excluded.desc THEN vector END "
      // Skip duplicates, ex: Alphabet is both GOOGL and GOOG
      "WHERE listed = 0;";
  // Delete companies that left the S&P 500
  const char *end = "DELETE FROM sp500_companies WHERE listed = 0;"
                    "COMMIT;";

  sqlite3_stmt *stmt = NULL;
  int result = 1;
  if (sqlite3_exec(handle, begin, NULL, NULL, NULL) == SQLITE_OK &&
      sqlite3_prepare_v2(handle, upsert, -1, &stmt, NULL) == SQLITE_OK) {
    result = 0;
  }

  // Iterate over the linked list, reusing the prepared statement per row
  for (Companies *cur = companies; cur != NULL && !result; cur = cur->next) {
    char *name = name_of(cur->article);
    sqlite3_bind_text(stmt, 1, cur->article, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, cur->desc, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, cur->symbol, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, cur->sector, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 6, cur->industry, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 7, cur->headquarters, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 8, cur->founded, -1, SQLITE_STATIC);
    free(name);

    result = sqlite3_step(stmt) != SQLITE_DONE;
    sqlite3_reset(stmt);
  }

  if (!result) {
    result = sqlite3_exec(handle, end, NULL, NULL, NULL) != SQLITE_OK;
  }
  if (result) {
    fprintf(stderr, "sp500_companies sync failed: %s\n",
            sqlite3_errmsg(handle));
  }

  // Close, undoes everything if COMMIT failed
  sqlite3_finalize(stmt);
  sqlite3_close(handle);
  return result;
}
