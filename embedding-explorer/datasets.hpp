#ifndef EXPLORER_DATASETS_HPP
#define EXPLORER_DATASETS_HPP

#include <iostream>
#include <stdexcept> // runtime_error

#include <devpost/fetch.h>   // Hackathons
#include <github/fetch.h>    // Repos
#include <wikipedia/fetch.h> // S&P 500
#include <yc/fetch.h>        // Y Combinator

#include "database.hpp" // sqlite3 helpers

struct Dataset {
  const char *id;      // ex: hackmit, in /datasets/hackmit
  const char *label;   // ex: HackMIT
  const char *table;   // ex: projects
  bool is_hackathon;   // Has years, winners and prizes
  const char *pending; // Query for rows without a vector
  const char *served;  // Query for rows to send to the website
  const char *parts;   // Query for years or batches, nullptr if none

  // Fetch rows into table
  void (*fetch_rows)(const Dataset &dataset);
  // Fetch text to embed for one row, nullptr if it's already in the table
  int (*fetch_text)(const char *key, char **text);
};

/****************************Queries****************************/
// ?1 -> dataset id, ex: hackmit
// ?2 -> year or batch, ex: 2018, winter-2021 (empty for all)

// GitHub, top 1000 repos by stars
inline const char *repos_pending =
    "SELECT id, name FROM (SELECT * FROM repos ORDER BY stars DESC LIMIT 1000) "
    "WHERE vector IS NULL;";
inline const char *repos_served =
    "SELECT * FROM repos WHERE vector IS NOT NULL "
    "ORDER BY stars DESC LIMIT 1000;";

// Hackathons
inline const char *projects_pending =
    "SELECT id, slug FROM projects WHERE vector IS NULL AND hackathon = ?1;";
inline const char *projects_served =
    "SELECT * FROM projects WHERE vector IS NOT NULL AND hackathon = ?1 "
    "AND (?2 = '' OR year = ?2) ORDER BY id;";
inline const char *projects_years =
    "SELECT DISTINCT year FROM projects WHERE hackathon = ?1 "
    "AND year IS NOT NULL AND vector IS NOT NULL ORDER BY year DESC;";

// S&P 500
inline const char *sp500_pending =
    "SELECT id, desc FROM sp500_companies WHERE vector IS NULL AND desc != '';";
inline const char *sp500_served =
    "SELECT id, name, desc, symbol, sector, industry, headquarters, founded, "
    "'https://en.wikipedia.org/wiki/' || replace(article, ' ', '_') AS url, "
    "vector FROM sp500_companies WHERE vector IS NOT NULL ORDER BY id;";

// Y Combinator
inline const char *yc_pending = // tagline + "\n" + description
    "SELECT id, trim(coalesce(tagline, '') || char(10) || "
    "coalesce(description, ''), char(10)) AS text "
    "FROM yc_companies WHERE vector IS NULL AND text != '';";
inline const char *yc_served =
    "SELECT id, name, tagline, batch, status, industry, "
    "'https://www.ycombinator.com/companies/' || slug AS url, "
    "vector FROM yc_companies WHERE vector IS NOT NULL "
    "AND (?2 = '' OR lower(replace(batch, ' ', '-')) = ?2) " // winter-2021
    "ORDER BY id;";
inline const char *yc_batches = // By year, then by season
    "SELECT DISTINCT batch FROM yc_companies "
    "WHERE vector IS NOT NULL AND batch LIKE '% 20__' " // ex: Winter 2021
    "ORDER BY substr(batch, -4) DESC, "
    "instr('Winter Spring Summer Fall', substr(batch, 1, 4)) DESC;";

/****************************Fetching****************************/

inline void fetch_github(const Dataset &dataset) {
  if (fetch_repos_star_range(50000, -1) < 0 || // 50k and up
      fetch_repos_star_range(40000, 49999) < 0 ||
      fetch_repos_star_range(30000, 39999) < 0)
    throw std::runtime_error("Repository fetch failed");
}

inline void fetch_hackathon(const Dataset &dataset) {
  if (fetch_hackathon_projects(dataset.id, dataset.label, 0)) // 0 = all years
    std::cerr << dataset.id << ": some galleries failed\n";
}

inline void fetch_sp500(const Dataset &dataset) {
  if (fetch_sp500_companies())
    throw std::runtime_error("Company fetch failed");
}

inline void fetch_yc(const Dataset &dataset) {
  if (fetch_yc_companies())
    throw std::runtime_error("Company fetch failed");
}

/****************************Datasets****************************/

inline const Dataset datasets[] = {
    {"github", "GitHub", "repos", false, repos_pending, repos_served, nullptr,
     fetch_github, fetch_readme},

    // Hackathons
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

    // Companies
    {"sp500", "S&P 500", "sp500_companies", false, sp500_pending, sp500_served,
     nullptr, fetch_sp500, nullptr},
    {"yc", "Y Combinator", "yc_companies", false, yc_pending, yc_served,
     yc_batches, fetch_yc, nullptr},
};

/*
 * Check if dataset's table was created by a fetch yet
 */
inline bool has_table(sqlite3 *db, const Dataset &dataset) {
  if (dataset.is_hackathon) // Old projects tables don't have hackathon
    return has_column(db, dataset.table, "hackathon");
  return has_column(db, dataset.table, "id");
}

#endif
