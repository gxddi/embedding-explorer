#ifndef EXPLORER_SYNC_HPP
#define EXPLORER_SYNC_HPP

#include <chrono>  // seconds
#include <cstdlib> // free
#include <iostream>
#include <stop_token>
#include <string>
#include <thread> // sleep_for
#include <vector>

#include "database.hpp" // sqlite3 helpers
#include "datasets.hpp" // List of datasets and their queries
#include "embedder.hpp" // Embedding model
#include "view.hpp"     // PCA and nearest points

struct PendingRow {
  sqlite3_int64 id;
  std::string text; // Text to embed or name to fetch it, ex: torvalds/linux
};

/*
 * Get all rows selected by query
 */
inline std::vector<PendingRow> select_rows(sqlite3 *db, const char *query,
                                           const Dataset &dataset) {
  std::vector<PendingRow> rows;
  if (!has_table(db, dataset))
    return rows;

  Statement select = prepare(db, query);
  sqlite3_bind_text(select.get(), 1, dataset.id, -1, SQLITE_STATIC);
  while (step(select.get()) == SQLITE_ROW) {
    PendingRow row;
    row.id = sqlite3_column_int64(select.get(), 0);
    row.text = column_text(select.get(), 1);
    rows.push_back(row);
  }
  return rows;
}

/*
 * Embed rows that don't have a vector yet
 */
inline void sync_vectors(sqlite3 *db, const Dataset &dataset,
                         Embedder &embedder, Views &views) {
  std::vector<PendingRow> rows = select_rows(db, dataset.pending, dataset);
  if (rows.empty())
    return;

  Statement update = prepare(db, "UPDATE " + std::string(dataset.table) +
                                     " SET vector = ?1 WHERE id = ?2;");
  int written = 0;
  for (const PendingRow &row : rows) {
    // Fetch text if it's not in the table
    std::string text = row.text;
    if (dataset.fetch_text) {
      char *content = nullptr;
      int failed = dataset.fetch_text(row.text.c_str(), &content);
      text = !failed && content ? content : "";
      std::free(content);
      if (text.empty())
        continue;
    }

    // Embed text
    torch::Tensor vector = embedder.embed(text);

    // Write vector to row
    sqlite3_bind_blob(update.get(), 1, vector.data_ptr<float>(),
                      vector.numel() * sizeof(float), SQLITE_TRANSIENT);
    sqlite3_bind_int64(update.get(), 2, row.id);
    step(update.get());
    sqlite3_reset(update.get());

    // Show progress on the website every 100 rows
    written++;
    if (written % 100 == 0)
      views.rows_changed();
  }
}

/*
 * Fetch prizes of a hackathon's winners
 */
inline void sync_prizes(sqlite3 *db, const Dataset &dataset) {
  const char *pending = "SELECT id, slug FROM projects WHERE hackathon = ?1 "
                        "AND winner = 1 AND prizes IS NULL;";
  std::vector<PendingRow> rows = select_rows(db, pending, dataset);
  if (rows.empty())
    return;

  Statement update =
      prepare(db, "UPDATE projects SET prizes = ?1 WHERE id = ?2;");
  for (const PendingRow &row : rows) {
    // Fetch prizes
    char *prizes = nullptr;
    if (fetch_project_prizes(row.text.c_str(), &prizes) || !prizes) {
      std::free(prizes);
      continue;
    }

    // Write prizes to row
    sqlite3_bind_text(update.get(), 1, prizes, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(update.get(), 2, row.id);
    std::free(prizes);
    step(update.get());
    sqlite3_reset(update.get());
  }
}

/*
 * Fetch and embed all datasets, once an hour
 */
inline void sync_datasets(std::stop_token stop, Embedder &embedder,
                          Views &views) {
  Database db = open_database();

  // Sync loop
  while (!stop.stop_requested()) {
    for (const Dataset &dataset : datasets) {
      try {
        // Fetch rows
        dataset.fetch_rows(dataset);

        // Embed new rows
        sync_vectors(db.get(), dataset, embedder, views);
        if (dataset.is_hackathon)
          sync_prizes(db.get(), dataset);

        // Rebuild view so the next client doesn't wait for it
        views.rows_changed();
        views.get(db.get(), dataset.id, dataset, "");
      } catch (const std::exception &e) {
        std::cerr << dataset.id << ": " << e.what() << "\n";
      }
    }

    // Wait an hour
    for (int i = 0; i < 3600 && !stop.stop_requested(); i++) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
    }
  }
}

#endif
