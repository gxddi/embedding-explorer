#include <charconv>
#include <csignal>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "database.hpp"
#include "datasets.hpp"
#include "embedder.hpp"
#include "server_tools/http.hpp"
#include "sync.hpp"
#include "view.hpp"

using json = nlohmann::json;

// Local dataset server, at http://127.0.0.1:1026
//
// GET /datasets lists them, with the years of each hackathon and yc's batches.
// GET /datasets/<id> returns one: github, sp500, yc or a hackathon.
// GET /datasets/hackmit/2018 returns one year of a hackathon.
// GET /datasets/yc/winter-2021 returns one batch of yc.
// POST <any of those>/embed accepts {"description": "..."}, and returns the
// same dataset with where that text lands in it.
//
// Sync runs in the background. User embeddings stay in memory.
//
// The rest, in the order it is used:
//   database.hpp  running queries
//   datasets.hpp  what the datasets are, and where each one comes from
//   embedder.hpp  text to vector
//   sync.hpp      fetches and embeds new rows, every hour
//   view.hpp      vectors to 3D points, categories and nearest points

constexpr int port = 1026;

// What a dataset can be split into, newest first: [2018, 2017] for a hackathon,
// ["Winter 2021", "Fall 2020"] for yc
json list_parts(sqlite3 *db, const Dataset &dataset) {
  json parts = json::array();
  if (!has_table(db, dataset))
    return parts;
  Statement select = prepare(db, dataset.parts);
  // Binding a value the query does not ask for does nothing
  sqlite3_bind_text(select.get(), 1, dataset.id, -1, SQLITE_STATIC);
  while (step(select.get()) == SQLITE_ROW)
    parts.push_back(column_json(select.get(), 0));
  return parts;
}

// {"github": {"label": "GitHub"}, "yc": {"label": ..., "batches": [...]}, ...,
//  "hackathons": [{"id": "hackmit", "label": "HackMIT", "years": [...]}, ...]}
json list_datasets(sqlite3 *db) {
  json list = {{"hackathons", json::array()}};
  for (const Dataset &dataset : datasets) {
    if (dataset.is_hackathon) {
      list["hackathons"].push_back({{"id", dataset.id},
                                    {"label", dataset.label},
                                    {"years", list_parts(db, dataset)}});
      continue;
    }
    list[dataset.id] = {{"label", dataset.label}};
    if (dataset.parts)
      list[dataset.id]["batches"] = list_parts(db, dataset);
  }
  return list;
}

bool is_year(const std::string &text) {
  int year = 0;
  const char *end = text.data() + text.size();
  auto [stopped_at, error] = std::from_chars(text.data(), end, year);
  return error == std::errc() && stopped_at == end && year > 0;
}

// Find the dataset that "github", "hackmit/2018" or "yc/winter-2021" names, and
// put what follows the slash in part. Returns null when there is none.
const Dataset *find_dataset(const std::string &name, std::string &part) {
  size_t slash = name.find('/');
  bool has_slash = slash != std::string::npos;
  std::string id = name.substr(0, slash);
  part = has_slash ? name.substr(slash + 1) : "";

  for (const Dataset &dataset : datasets) {
    if (id != dataset.id)
      continue;
    if (has_slash && !dataset.parts)
      return nullptr;
    if (dataset.is_hackathon && !part.empty() && !is_year(part))
      return nullptr;
    return &dataset;
  }
  return nullptr;
}

void send_error(int client, const std::string &status, const char *message) {
  send_response(client, status, json{{"error", message}}.dump());
}

// Answer one request
void respond(int client, sqlite3 *db, Embedder &embedder, Views &views) {
  Request request;
  if (!read_request(client, request))
    return send_error(client, "400 Bad Request", "Invalid request");

  std::string_view path = request.path;
  path = path.substr(0, path.find('?'));

  if (path == "/datasets" && request.method == "GET")
    return send_response(client, "200 OK", list_datasets(db).dump());

  // Cut "/datasets/hackmit/2018/embed" down to "hackmit/2018"
  constexpr std::string_view prefix = "/datasets/", suffix = "/embed";
  if (!path.starts_with(prefix))
    return send_error(client, "404 Not Found", "Unknown dataset or route");
  path.remove_prefix(prefix.size());
  bool is_embed = path.ends_with(suffix);
  if (is_embed)
    path.remove_suffix(suffix.size());

  std::string name(path);
  std::string part;
  const Dataset *dataset = find_dataset(name, part);
  if (!dataset)
    return send_error(client, "404 Not Found", "Unknown dataset or route");
  if (request.method != (is_embed ? "POST" : "GET"))
    return send_error(client, "405 Method Not Allowed", "Method not allowed");

  if (!is_embed) {
    auto view = views.get(db, name, *dataset, part);
    return send_response(client, "200 OK", view->body + "}");
  }

  json body = json::parse(request.body, nullptr, false); // false: do not throw
  std::string description;
  if (body.is_object() && body.contains("description") &&
      body["description"].is_string())
    description = body["description"];
  if (description.empty() || description.size() > max_text_bytes)
    return send_error(client, "400 Bad Request",
                      "description must be 1-32768 bytes");

  torch::Tensor vector = embedder.embed(description);
  auto view = views.get(db, name, *dataset, part);
  send_response(client, "200 OK",
                views.embed_response(*view, vector, description));
}

// Open the port, to this computer only
int listen_locally() {
  int listener = socket(AF_INET, SOCK_STREAM, 0);
  if (listener == -1)
    throw std::runtime_error("Socket creation failed");
  int reuse = 1;
  setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) <
          0 ||
      listen(listener, 64) < 0) {
    close(listener);
    throw std::runtime_error("Listen failed");
  }
  return listener;
}

int main() {
  // A client that hangs up early should not end the program
  std::signal(SIGPIPE, SIG_IGN);
  try {
    Embedder embedder;
    Database db = open_database();
    Views views(embedder);

    int listener = listen_locally();
    std::jthread sync(
        [&](std::stop_token stop) { sync_datasets(stop, embedder, views); });
    std::cout << "Server running at http://127.0.0.1:" << port << "\n";

    // Serve requests, one thread each so an embed does not hold up a GET.
    while (true) {
      int client = accept(listener, nullptr, nullptr);
      if (client < 0)
        continue;
      timeval timeout{5, 0}; // seconds
      setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
      setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
      std::thread([&, client] {
        try {
          respond(client, db.get(), embedder, views);
        } catch (const std::exception &error) {
          std::cerr << error.what() << '\n';
          send_error(client, "500 Internal Server Error", "Request failed");
        }
        close(client);
      }).detach();
    }
  } catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
