#ifndef EXPLORER_DATABASE_HPP
#define EXPLORER_DATABASE_HPP

#include <memory>    // unique_ptr
#include <stdexcept> // runtime_error
#include <string>

#include <sqlite3.h>

// sqlite3 objects that close themselves
using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

/*
 * Open connection to data/main.db
 */
inline Database open_database() {
  sqlite3 *handle = nullptr;
  int result = sqlite3_open(EXPLORER_DB_PATH, &handle);
  Database db(handle, sqlite3_close);
  if (result != SQLITE_OK)
    throw std::runtime_error(sqlite3_errmsg(handle));

  sqlite3_busy_timeout(handle, 5000); // Wait up to 5s for other writers
  return db;
}

/*
 * Compile query into a statement
 */
inline Statement prepare(sqlite3 *db, const std::string &query) {
  sqlite3_stmt *stmt = nullptr;
  if (sqlite3_prepare_v2(db, query.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
    throw std::runtime_error(sqlite3_errmsg(db));
  return Statement(stmt, sqlite3_finalize);
}

/*
 * Go to next row, returns SQLITE_ROW or SQLITE_DONE after the last one
 */
inline int step(sqlite3_stmt *stmt) {
  int result = sqlite3_step(stmt);
  if (result != SQLITE_ROW && result != SQLITE_DONE)
    throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(stmt)));
  return result;
}

/*
 * Get text from a column of the current row
 */
inline std::string column_text(sqlite3_stmt *stmt, int column) {
  return (const char *)sqlite3_column_text(stmt, column);
}

/*
 * Check if table exists and has column
 */
inline bool has_column(sqlite3 *db, const char *table, const char *column) {
  Statement find =
      prepare(db, "SELECT 1 FROM pragma_table_info(?1) WHERE name = ?2;");
  sqlite3_bind_text(find.get(), 1, table, -1, SQLITE_STATIC);
  sqlite3_bind_text(find.get(), 2, column, -1, SQLITE_STATIC);
  return sqlite3_step(find.get()) == SQLITE_ROW;
}

#endif
