#ifndef EXPLORER_VIEW_HPP
#define EXPLORER_VIEW_HPP

#include <algorithm> // min
#include <atomic>
#include <cmath>   // round
#include <cstdint> // types (int64_t, uint64_t)
#include <map>
#include <memory> // shared_ptr
#include <mutex>
#include <sstream> // istringstream
#include <string>
#include <tuple> // tie
#include <vector>

#include <nlohmann/json.hpp>
#include <torch/torch.h>

#include "database.hpp" // sqlite3 helpers
#include "datasets.hpp" // List of datasets and their queries
#include "embedder.hpp" // Embedding model

using namespace std;
using json = nlohmann::json;

// Each point gets the category its vector is closest to
inline const std::vector<std::string> category_labels = {
    "AI & machine learning",    "Web & mobile apps",
    "Developer tools",          "Systems & infrastructure",
    "Data & science",           "Games & graphics",
    "Health",                   "Education & social good",
};

constexpr int64_t nearest_count = 8; // Neighbours returned for embedded text

// A dataset ready to be drawn by the website
struct View {
  uint64_t generation; // Compared to Views::generation, old ones are rebuilt
  std::string body;    // json response without the last }
  torch::Tensor mean;  // [768] average vector
  torch::Tensor basis; // [768, 3] x, y and z directions from PCA
  torch::Tensor unit;  // [n_points, 768] vectors of length 1
};

/*
 * Round to 4 decimals
 */
inline double rounded(double value) { return std::round(value * 1e4) / 1e4; }

/*
 * Scale vectors to length 1
 */
inline torch::Tensor to_unit(const torch::Tensor &vectors) {
  return torch::nn::functional::normalize(
      vectors, torch::nn::functional::NormalizeFuncOptions().dim(-1));
}

/*
 * Convert a column of the current row to json
 */
inline json column_json(sqlite3_stmt *row, int column) {
  std::string name = sqlite3_column_name(row, column);
  int type = sqlite3_column_type(row, column);

  if (name == "winner") { // 0 or 1
    return sqlite3_column_int(row, column) != 0;
  } else if (name == "prizes") { // One prize per line
    json prizes = json::array();
    if (type == SQLITE_TEXT) {
      std::istringstream lines(column_text(row, column));
      std::string line;
      while (std::getline(lines, line)) {
        if (!line.empty())
          prizes.push_back(line);
      }
    }
    return prizes;
  } else if (type == SQLITE_NULL) {
    return nullptr;
  } else if (type == SQLITE_INTEGER) {
    return sqlite3_column_int64(row, column);
  }
  return column_text(row, column);
}

/*
 * Read rows of a dataset into a list of points, and their vectors into vectors
 */
inline json read_points(sqlite3 *db, const Dataset &dataset,
                        const std::string &part,
                        std::vector<float> &vectors) {
  json points = json::array();
  if (!has_table(db, dataset))
    return points;

  Statement select = prepare(db, dataset.served);
  sqlite3_stmt *row = select.get();
  sqlite3_bind_text(row, 1, dataset.id, -1, SQLITE_STATIC);
  sqlite3_bind_text(row, 2, part.c_str(), -1, SQLITE_STATIC);

  while (step(row) == SQLITE_ROW) {
    json point;
    for (int i = 0; i < sqlite3_column_count(row); i++) {
      std::string name = sqlite3_column_name(row, i);
      if (name != "vector") { // ex: name, stars, tagline
        point[name] = column_json(row, i);
        continue;
      }

      // Append vector
      if (sqlite3_column_type(row, i) != SQLITE_BLOB ||
          sqlite3_column_bytes(row, i) != vector_size * sizeof(float))
        throw std::runtime_error("Invalid stored embedding size");
      const float *values = (const float *)sqlite3_column_blob(row, i);
      vectors.insert(vectors.end(), values, values + vector_size);
    }
    points.push_back(point);
  }
  return points;
}

/*
 * PCA, find the 3 directions where points are the most spread out
 */
inline torch::Tensor find_basis(const torch::Tensor &centered) {
  torch::Tensor basis = torch::zeros({vector_size, 3});
  int64_t n_points = centered.size(0);
  if (n_points < 2)
    return basis;

  // Eigenvectors of covariance matrix [768, 768]
  torch::Tensor values, vectors;
  std::tie(values, vectors) =
      torch::linalg_eigh(centered.transpose(0, 1).matmul(centered));

  // Take the last 3, they're sorted from least to most spread out
  // ex: 2 points only make a line, so 1 direction
  int64_t n_directions = std::min<int64_t>(3, n_points - 1);
  basis.slice(1, 0, n_directions)
      .copy_(vectors.slice(1, vector_size - n_directions).flip(1));
  return basis;
}

/*
 * Find closest category to each vector and how similar it is
 */
inline void categorize(const torch::Tensor &unit,
                       const torch::Tensor &category_vectors,
                       torch::Tensor &category, torch::Tensor &similarity) {
  std::tie(similarity, category) =
      unit.matmul(category_vectors.transpose(0, 1)).max(-1);
}

/*
 * Build view of a dataset
 */
// name -> ex: github, hackmit/2018, yc/winter-2021
// part -> ex: 2018, winter-2021 (empty for all)
inline std::shared_ptr<View>
build_view(sqlite3 *db, const std::string &name, const Dataset &dataset,
           const std::string &part, const torch::Tensor &category_vectors,
           uint64_t generation) {
  // Read points and vectors from database
  std::vector<float> vectors;
  json points = read_points(db, dataset, part, vectors);
  int64_t n_points = points.size();
  torch::Tensor matrix =
      torch::from_blob(vectors.data(), {n_points, vector_size},
                       torch::kFloat32)
          .clone();
  if (!torch::isfinite(matrix).all().item<bool>())
    throw std::runtime_error("Invalid stored embedding");

  // PCA
  std::shared_ptr<View> view = std::make_shared<View>();
  view->generation = generation;
  view->mean = n_points ? matrix.mean(0) : torch::zeros({vector_size});
  torch::Tensor centered = matrix - view->mean;
  view->basis = find_basis(centered);
  torch::Tensor positions = centered.matmul(view->basis).contiguous();

  // Categories
  view->unit = to_unit(matrix);
  torch::Tensor categories, similarities;
  categorize(view->unit, category_vectors, categories, similarities);

  // Add position and category to each point
  const float *position = positions.data_ptr<float>(); // x, y, z, x, y, z, ...
  const int64_t *category = categories.data_ptr<int64_t>();
  const float *similarity = similarities.data_ptr<float>();
  for (int64_t i = 0; i < n_points; i++) {
    points[i]["position"] = {rounded(position[i * 3]),
                             rounded(position[i * 3 + 1]),
                             rounded(position[i * 3 + 2])};
    points[i]["category"] = category[i];
    points[i]["similarity"] = rounded(similarity[i]);
  }

  // Construct response
  json response;
  response["dataset"] = name;
  response["categories"] = category_labels;
  response["points"] = points;
  if (dataset.is_hackathon) {
    response["hackathon"] = dataset.id;
    response["year"] = nullptr;
    if (!part.empty())
      response["year"] = std::stoi(part);
  }
  view->body = response.dump();
  view->body.pop_back(); // remove last }, embed_response adds to it
  return view;
}

// Views built so far, shared by all threads
class Views {
public:
  torch::Tensor category_vectors; // [8, 768]
  std::atomic<uint64_t> generation = 1;
  std::mutex views_mutex;
  std::map<std::string, std::shared_ptr<View>> views; // ex: hackmit/2018

  explicit Views(Embedder &embedder) {
    // Embed categories
    std::vector<torch::Tensor> vectors;
    for (const std::string &label : category_labels) {
      vectors.push_back(embedder.embed(label));
    }
    category_vectors = to_unit(torch::stack(vectors));
  }

  /*
   * Make all views outdated
   */
  void rows_changed() { generation++; }

  /*
   * Get view of a dataset, building it if it's new or outdated
   */
  std::shared_ptr<View> get(sqlite3 *db, const std::string &name,
                            const Dataset &dataset, const std::string &part) {
    std::lock_guard<std::mutex> lock(views_mutex);
    uint64_t current = generation;
    if (views.contains(name) && views[name]->generation == current)
      return views[name];

    std::shared_ptr<View> view =
        build_view(db, name, dataset, part, category_vectors, current);
    if (view->unit.size(0) > 0) // Don't store empty ones, ex: hackmit/1999
      views[name] = view;
    return view;
  }

  /*
   * Construct response with the view's points and the embedded text
   */
  std::string embed_response(const View &view, const torch::Tensor &vector,
                             const std::string &description) {
    // Position with the same PCA as the points
    torch::Tensor position = (vector - view.mean).matmul(view.basis);

    // Category
    torch::Tensor unit = to_unit(vector);
    torch::Tensor category, similarity;
    categorize(unit, category_vectors, category, similarity);

    // Nearest points by cosine similarity
    json nearest = json::array(); // indexes of points, closest first
    int64_t count = std::min(nearest_count, view.unit.size(0));
    if (count > 0) {
      torch::Tensor similarities, indexes;
      std::tie(similarities, indexes) = view.unit.matmul(unit).topk(count);
      for (int64_t i = 0; i < count; i++) {
        nearest.push_back(indexes[i].item<int64_t>());
      }
    }

    // Construct response
    json query;
    query["description"] = description;
    query["position"] = {rounded(position[0].item<float>()),
                         rounded(position[1].item<float>()),
                         rounded(position[2].item<float>())};
    query["nearest"] = nearest;
    query["category"] = category.item<int64_t>();
    query["similarity"] = rounded(similarity.item<float>());
    return view.body + ",\"query\":" + query.dump() + "}";
  }
};

#endif
