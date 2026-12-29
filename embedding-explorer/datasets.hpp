#ifndef EXPLORER_DATASETS_HPP
#define EXPLORER_DATASETS_HPP

#include <iostream>
#include <stdexcept>

#include "database.hpp"

#include <devpost/fetch.h>
#include <github/fetch.h>
#include <wikipedia/fetch.h>
#include <yc/fetch.h>

struct Dataset {
  const char *id;    // what the url calls it, /datasets/<id>
  const char *label; // what the website calls it
  const char *table;
  bool is_hackathon; // its winners have prizes

  // Rows left to embed: their id, and the text to embed or what to fetch it by
  const char *pending;
  // Rows to serve, every column of them
  const char *served;
  // What it can be split into, newest first: years or batches. Null for none.
  const char *parts;

  // Fetch the newest rows into the table
  void (*fetch_rows)(const Dataset &dataset);
  // Fetch the text to embed for one row, null when pending already selects it
  int (*fetch_text)(const char *key, char **text);
};

/* The queries. ?1 is the dataset's id. ?2 is the part of it the url asked for,
 * "2018" or "winter-2021", and empty for all of it. */

// Only the 1000 most starred repos are embedded and served
inline const char *repos_pending =
    "SELECT id, name FROM (SELECT * FROM repos ORDER BY stars DESC LIMIT 1000) "
    "WHERE vector IS NULL;";
inline const char *repos_served =
    "SELECT * FROM repos WHERE vector IS NOT NULL "
    "ORDER BY stars DESC LIMIT 1000;";

inline const char *projects_pending =
    "SELECT id, slug FROM projects WHERE vector IS NULL AND hackathon = ?1;";
inline const char *projects_served =
    "SELECT * FROM projects WHERE vector IS NOT NULL AND hackathon = ?1 "
    "AND (?2 = '' OR year = ?2) ORDER BY id;";
inline const char *projects_years =
    "SELECT DISTINCT year FROM projects WHERE hackathon = ?1 "
    "AND year IS NOT NULL AND vector IS NOT NULL ORDER BY year DESC;";

inline const char *sp500_pending =
    "SELECT id, desc FROM sp500_companies WHERE vector IS NULL AND desc != '';";
inline const char *sp500_served =
    "SELECT id, name, desc, symbol, sector, industry, headquarters, founded, "
    "'https://en.wikipedia.org/wiki/' || replace(article, ' ', '_') AS url, "
    "vector FROM sp500_companies WHERE vector IS NOT NULL ORDER BY id;";

inline const char *yc_pending =
    "SELECT id, trim(coalesce(tagline, '') || char(10) || "
    "coalesce(description, ''), char(10)) AS text "
    "FROM yc_companies WHERE vector IS NULL AND text != '';";
// Served without the descriptions, which would be most of the response
inline const char *yc_served =
    "SELECT id, name, tagline, batch, status, industry, "
    "'https://www.ycombinator.com/companies/' || slug AS url, "
    "vector FROM yc_companies WHERE vector IS NOT NULL "
    // "Winter 2021" is winter-2021 in the url
    "AND (?2 = '' OR lower(replace(batch, ' ', '-')) = ?2) ORDER BY id;";
// Newest first: by year, then by where the season is in the list of them. One
// company's batch is "Unspecified", which is left out.
inline const char *yc_batches =
    "SELECT DISTINCT batch FROM yc_companies "
    "WHERE vector IS NOT NULL AND batch LIKE '% 20__' "
    "ORDER BY substr(batch, -4) DESC, "
    "instr('Winter Spring Summer Fall', substr(batch, 1, 4)) DESC;";

/* What fetches the rows. One that throws is tried again on the next sync. */

inline void fetch_github(const Dataset &) {
  if (fetch_repos_star_range(50000, -1) < 0 ||
      fetch_repos_star_range(40000, 49999) < 0 ||
      fetch_repos_star_range(30000, 39999) < 0)
    throw std::runtime_error("Repository fetch failed");
}

inline void fetch_hackathon(const Dataset &hackathon) {
  // 0 is every year. The galleries that did answer are still worth embedding.
  if (fetch_hackathon_projects(hackathon.id, hackathon.label, 0))
    std::cerr << hackathon.id << ": some galleries failed\n";
}

inline void fetch_sp500(const Dataset &) {
  if (fetch_sp500_companies())
    throw std::runtime_error("Company fetch failed");
}

inline void fetch_yc(const Dataset &) {
  if (fetch_yc_companies())
    throw std::runtime_error("Company fetch failed");
}

/* The datasets, in the order they are synced */

inline const Dataset datasets[] = {
    {"github", "GitHub", "repos", false, repos_pending, repos_served,
     nullptr, fetch_github, fetch_readme},

    {"uofthacks", "UofTHacks", "projects", true, projects_pending,
     projects_served, projects_years, fetch_hackathon,
     fetch_project_description},
    {"hackthenorth", "Hack the North", "projects", true, projects_pending,
     projects_served, projects_years, fetch_hackathon,
     fetch_project_description},
    {"treehacks", "TreeHacks", "projects", true, projects_pending,
     projects_served, projects_years, fetch_hackathon,
     fetch_project_description},
    {"hackmit", "HackMIT", "projects", true, projects_pending, projects_served,
     projects_years, fetch_hackathon, fetch_project_description},

    {"sp500", "S&P 500", "sp500_companies", false, sp500_pending, sp500_served,
     nullptr, fetch_sp500, nullptr},
    {"yc", "Y Combinator", "yc_companies", false, yc_pending, yc_served,
     yc_batches, fetch_yc, nullptr},
};

// Whether the dataset has been synced before, so its table is there. A projects
// table from before there were hackathons lacks that column until it is synced.
inline bool has_table(sqlite3 *db, const Dataset &dataset) {
  return has_column(db, dataset.table,
                    dataset.is_hackathon ? "hackathon" : "id");
}

#endif
