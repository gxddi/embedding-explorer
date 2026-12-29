#ifndef EXPLORER_VIEW_HPP
#define EXPLORER_VIEW_HPP

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <torch/torch.h>

#include "database.hpp"
#include "datasets.hpp"
#include "embedder.hpp"

using json = nlohmann::json;

// A view is a dataset the way the website draws it: every row a point in 3D,
// with a category.

// Embedded once at startup, every point is coloured by the one it is closest to
inline const std::vector<std::string> category_labels = {
    "AI & machine learning",    "Web & mobile apps",
    "Developer tools",          "Systems & infrastructure",
    "Data & science",           "Games & graphics",
    "Health",                   "Education & social good",
};

// How many of the closest points an embedded text is answered with
constexpr int64_t nearest_count = 8;

struct View {
  uint64_t generation; // of the rows it was built from
  std::string body;    // the GET response, without its closing brace so that an
                       // embed only appends its query to it
  torch::Tensor mean;  // [768], the middle of the points
  torch::Tensor basis; // [768, 3], the three directions they spread most along
  torch::Tensor unit;  // [points, 768], their vectors scaled to length 1
};

// Four decimals, more would only make the response longer
inline double rounded(double value) { return std::round(value * 1e4) / 1e4; }

// Scale vectors to length 1, so multiplying two gives their cosine similarity
inline torch::Tensor to_unit(const torch::Tensor &vectors) {
  return torch::nn::functional::normalize(
      vectors, torch::nn::functional::NormalizeFuncOptions().dim(-1));
}

// One column of a row as json
inline json column_json(sqlite3_stmt *row, int column) {
  std::string name = sqlite3_column_name(row, column);
  int type = sqlite3_column_type(row, column);
  if (name == "winner")
    return sqlite3_column_int(row, column) != 0;
  if (name == "prizes") { // one per line, to a list
    json prizes = json::array();
    if (type == SQLITE_TEXT) {
      std::istringstream lines(column_text(row, column));
      for (std::string line; std::getline(lines, line);)
        if (!line.empty())
          prizes.push_back(line);
    }
    return prizes;
  }
  if (type == SQLITE_NULL)
    return nullptr;
  if (type == SQLITE_INTEGER)
    return sqlite3_column_int64(row, column);
  return column_text(row, column);
}

// Read the rows of a dataset, or of one part of it: the vector column of each onto the end of vectors, and
// the others into the list of points it returns
inline json read_points(sqlite3 *db, const Dataset &dataset,
                        const std::string &part,
                        std::vector<float> &vectors) {
  json points = json::array();
  if (!has_table(db, dataset))
    return points;
  Statement select = prepare(db, dataset.served);
  sqlite3_stmt *row = select.get();
  // Binding a value the query does not ask for does nothing
  sqlite3_bind_text(row, 1, dataset.id, -1, SQLITE_STATIC);
  sqlite3_bind_text(row, 2, part.c_str(), -1, SQLITE_STATIC);

  while (step(row) == SQLITE_ROW) {
    json point;
    for (int column = 0; column < sqlite3_column_count(row); ++column) {
      std::string name = sqlite3_column_name(row, column);
      if (name != "vector") {
        point[name] = column_json(row, column);
        continue;
      }
      if (sqlite3_column_type(row, column) != SQLITE_BLOB ||
          sqlite3_column_bytes(row, column) != vector_size * sizeof(float))
        throw std::runtime_error("Invalid stored embedding size");
      const float *vector =
          static_cast<const float *>(sqlite3_column_blob(row, column));
      vectors.insert(vectors.end(), vector, vector + vector_size);
    }
    points.push_back(std::move(point));
  }
  return points;
}

// PCA: the three directions the points spread most along, as columns [768, 3].
// From the 768 x 768 covariance rather than an SVD of every point, which is
// what keeps a dataset of thousands of points quick to rebuild.
inline torch::Tensor principal_directions(const torch::Tensor &centered) {
  torch::Tensor basis = torch::zeros({vector_size, 3});
  int64_t count = centered.size(0);
  if (count < 2)
    return basis;
  auto [values, vectors] =
      torch::linalg_eigh(centered.transpose(0, 1).matmul(centered));
  // Two points only spread along one direction, three along two
  int64_t directions = std::min<int64_t>(3, count - 1);
  // Eigenvalues come back ascending, the principal components are the last
  basis.slice(1, 0, directions)
      .copy_(vectors.slice(1, vector_size - directions).flip(1));
  return basis;
}

// The closest category to each unit vector, and how similar it is
inline std::pair<torch::Tensor, torch::Tensor>
categorize(const torch::Tensor &unit, const torch::Tensor &categories) {
  auto [similarity, category] = unit.matmul(categories.transpose(0, 1)).max(-1);
  return {category, similarity};
}

// Build the view of a dataset, or of one part of it. name is how the url named
// it: "github", "hackmit/2018" or "yc/winter-2021".
inline std::shared_ptr<const View>
build_view(sqlite3 *db, const std::string &name, const Dataset &dataset,
           const std::string &part, const torch::Tensor &category_vectors,
           uint64_t generation) {
  std::vector<float> vectors;
  json points = read_points(db, dataset, part, vectors);
  int64_t count = points.size();
  torch::Tensor matrix =
      torch::from_blob(vectors.data(), {count, vector_size}, torch::kFloat32)
          .clone();
  if (!torch::isfinite(matrix).all().item<bool>())
    throw std::runtime_error("Invalid stored embedding");

  auto view = std::make_shared<View>();
  view->generation = generation;
  view->mean = count ? matrix.mean(0) : torch::zeros({vector_size});
  torch::Tensor centered = matrix - view->mean;
  view->basis = principal_directions(centered);
  view->unit = to_unit(matrix);

  // Add each point's position and category to it
  torch::Tensor positions = centered.matmul(view->basis).contiguous();
  auto [categories, similarities] = categorize(view->unit, category_vectors);
  auto position = positions.accessor<float, 2>();
  auto category = categories.accessor<int64_t, 1>();
  auto similarity = similarities.accessor<float, 1>();
  for (int64_t i = 0; i < count; ++i) {
    points[i]["position"] = {rounded(position[i][0]), rounded(position[i][1]),
                             rounded(position[i][2])};
    points[i]["category"] = category[i];
    points[i]["similarity"] = rounded(similarity[i]);
  }

  json response = {{"dataset", name},
                   {"categories", category_labels},
                   {"points", std::move(points)}};
  if (dataset.is_hackathon) {
    response["hackathon"] = dataset.id;
    response["year"] = part.empty() ? json(nullptr) : json(std::stoi(part));
  }
  view->body = response.dump();
  view->body.pop_back();
  return view;
}

// Every view asked for so far, each kept until sync changes its rows
class Views {
public:
  explicit Views(Embedder &embedder) {
    std::vector<torch::Tensor> vectors;
    for (const std::string &label : category_labels)
      vectors.push_back(embedder.embed(label));
    category_vectors = to_unit(torch::stack(vectors));
  }

  // Sync calls this after writing rows, so a view is rebuilt when next asked for
  void rows_changed() { ++generation; }

  std::shared_ptr<const View> get(sqlite3 *db, const std::string &name,
                                  const Dataset &dataset,
                                  const std::string &part) {
    std::lock_guard lock(mutex);
    uint64_t current = generation;
    auto kept = views.find(name);
    if (kept != views.end() && kept->second->generation == current)
      return kept->second;
    auto view = build_view(db, name, dataset, part, category_vectors, current);
    // An empty one is not kept, or made-up urls would slowly fill the memory
    if (view->unit.size(0) > 0)
      views[name] = view;
    return view;
  }

  // The view's response with "query" added: where the text lands on the view's
  // PCA, so the points around it stay where the GET put them, and the points
  // nearest it in the full 768 dimensions
  std::string embed_response(const View &view, const torch::Tensor &vector,
                             const std::string &description) const {
    torch::Tensor unit = to_unit(vector);
    torch::Tensor position = (vector - view.mean).matmul(view.basis);
    auto [category, similarity] = categorize(unit, category_vectors);

    json nearest = json::array(); // indices into points, closest first
    int64_t count = std::min(nearest_count, view.unit.size(0));
    if (count) {
      auto [similarities, indices] = view.unit.matmul(unit).topk(count);
      for (int64_t i = 0; i < count; ++i)
        nearest.push_back(indices[i].item<int64_t>());
    }

    json query = {{"description", description},
                  {"position",
                   {rounded(position[0].item<float>()),
                    rounded(position[1].item<float>()),
                    rounded(position[2].item<float>())}},
                  {"nearest", nearest},
                  {"category", category.item<int64_t>()},
                  {"similarity", rounded(similarity.item<float>())}};
    return view.body + ",\"query\":" + query.dump() + "}";
  }

private:
  torch::Tensor category_vectors; // [8, 768], unit vectors of category_labels
  std::atomic<uint64_t> generation = 1;
  std::mutex mutex;
  std::map<std::string, std::shared_ptr<const View>> views;
};

#endif
