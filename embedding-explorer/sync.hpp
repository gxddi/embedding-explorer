#ifndef EXPLORER_SYNC_HPP
#define EXPLORER_SYNC_HPP

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "database.hpp"
#include "datasets.hpp"
#include "embedder.hpp"
#include "view.hpp"

// Text the C fetchers hand back, freed with free()
using FetchedText = std::unique_ptr<char, decltype(&std::free)>;

// Collect what a query selects: a row's id, and a text. They are collected
// before any is worked on, so the query is not left open while rows change.
inline std::vector<std::pair<sqlite3_int64, std::string>>
select_rows(sqlite3 *db, const char *query, const Dataset &dataset) {
  std::vector<std::pair<sqlite3_int64, std::string>> rows;
  if (!has_table(db, dataset))
    return rows;
  Statement select = prepare(db, query);
  // Binding a value the query does not ask for does nothing
  sqlite3_bind_text(select.get(), 1, dataset.id, -1, SQLITE_STATIC);
  while (step(select.get()) == SQLITE_ROW)
    rows.emplace_back(sqlite3_column_int64(select.get(), 0),
                      column_text(select.get(), 1));
  return rows;
}

// Embed the rows that have no vector yet
inline void sync_vectors(sqlite3 *db, const Dataset &dataset,
                         Embedder &embedder, Views &views) {
  auto rows = select_rows(db, dataset.pending, dataset);
  if (rows.empty())
    return;
  Statement update = prepare(db, "UPDATE " + std::string(dataset.table) +
                                     " SET vector = ?1 WHERE id = ?2;");
  int written = 0;
  for (auto &[id, text] : rows) {
    if (dataset.fetch_text) {
      char *content = nullptr;
      int failed = dataset.fetch_text(text.c_str(), &content);
      FetchedText fetched(content, std::free);
      if (failed || !content || !*content)
        continue;
      text = content;
    }

    torch::Tensor vector = embedder.embed(text);
    sqlite3_bind_blob(update.get(), 1, vector.data_ptr<float>(),
                      vector.numel() * sizeof(float), SQLITE_TRANSIENT);
    sqlite3_bind_int64(update.get(), 2, id);
    step(update.get());
    sqlite3_reset(update.get());

    // Now and then, so a long sync shows up on the website as it goes
    if (++written % 100 == 0)
      views.rows_changed();
  }
}

// Fetch the prizes of a hackathon's winners
inline void sync_prizes(sqlite3 *db, const Dataset &hackathon) {
  const char *pending = "SELECT id, slug FROM projects WHERE hackathon = ?1 "
                        "AND winner = 1 AND prizes IS NULL;";
  auto rows = select_rows(db, pending, hackathon);
  if (rows.empty())
    return;
  Statement update =
      prepare(db, "UPDATE projects SET prizes = ?1 WHERE id = ?2;");
  for (const auto &[id, slug] : rows) {
    char *content = nullptr;
    int failed = fetch_project_prizes(slug.c_str(), &content);
    FetchedText prizes(content, std::free);
    if (failed || !content)
      continue;
    sqlite3_bind_text(update.get(), 1, content, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(update.get(), 2, id);
    step(update.get());
    sqlite3_reset(update.get());
  }
}

// Bring every dataset up to date, once an hour until asked to stop
inline void sync_datasets(std::stop_token stop, Embedder &embedder,
                          Views &views) {
  Database db = open_database();
  while (!stop.stop_requested()) {
    for (const Dataset &dataset : datasets) {
      try {
        dataset.fetch_rows(dataset);
        sync_vectors(db.get(), dataset, embedder, views);
        if (dataset.is_hackathon)
          sync_prizes(db.get(), dataset);
        views.rows_changed();
        // Build the view now, so the next request for it does not wait
        views.get(db.get(), dataset.id, dataset, "");
      } catch (const std::exception &error) {
        std::cerr << dataset.id << ": " << error.what() << '\n';
      }
    }
    // Datasets rarely change, so a pass an hour is plenty.
    for (int second = 0; second < 3600 && !stop.stop_requested(); ++second)
      std::this_thread::sleep_for(std::chrono::seconds(1));
  }
}

#endif
