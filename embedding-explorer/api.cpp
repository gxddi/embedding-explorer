#include <charconv> // from_chars
#include <csignal>  // Ignoring SIGPIPE
#include <cstdint>  // types (uint16_t, int32_t, ...)
#include <cstring>  // memset

#include <iostream>
#include <string>
#include <thread>

#include <netinet/in.h> // Main internet addr struct (sockaddr_in)
#include <sys/socket.h> // C sockets
#include <unistd.h>     // close()

#include <nlohmann/json.hpp>

#include "database.hpp"          // sqlite3 helpers
#include "datasets.hpp"          // List of datasets and their queries
#include "embedder.hpp"          // Embedding model
#include "server_tools/http.hpp" // Reading requests, sending responses
#include "sync.hpp"              // Fetching and embedding in the background
#include "view.hpp"              // PCA and nearest points

/*
 * Years of a hackathon or batches of yc, newest first
 */
json list_parts(sqlite3 *db, const Dataset &dataset) {
  json parts = json::array();
  if (!has_table(db, dataset))
    return parts;

  Statement select = prepare(db, dataset.parts);
  sqlite3_bind_text(select.get(), 1, dataset.id, -1, SQLITE_STATIC);
  while (step(select.get()) == SQLITE_ROW) {
    parts.push_back(column_json(select.get(), 0)); // ex: 2018, "Winter 2021"
  }
  return parts;
}

/*
 * Labels of all datasets, with the hackathons in a list of their own
 */
json list_datasets(sqlite3 *db) {
  json list;
  list["hackathons"] = json::array();

  for (const Dataset &dataset : datasets) {
    json item;
    item["label"] = dataset.label;

    if (dataset.is_hackathon) {
      item["id"] = dataset.id;
      item["years"] = list_parts(db, dataset);
      list["hackathons"].push_back(item);
    } else {
      if (dataset.parts) // only yc has batches
        item["batches"] = list_parts(db, dataset);
      list[dataset.id] = item;
    }
  }
  return list;
}

/*
 * Find dataset from its name in the path and load what's after the slash into
 * part. Returns nullptr if it doesn't exist.
 */
const Dataset *find_dataset(const std::string &name, std::string &part) {
  std::size_t slash = name.find('/'); // yc/winter-2021
                                      //   ^
  std::string id = name.substr(0, slash);
  if (slash != std::string::npos)
    part = name.substr(slash + 1);

  for (const Dataset &dataset : datasets) {
    if (id != dataset.id)
      continue;

    if (slash != std::string::npos && !dataset.parts) // ex: github/2018
      return nullptr;

    if (dataset.is_hackathon && !part.empty()) { // part has to be a year
      int year = 0;
      const char *end = part.data() + part.size();
      auto parsed = std::from_chars(part.data(), end, year);
      if (parsed.ec != std::errc() || parsed.ptr != end || year <= 0)
        return nullptr;
    }
    return &dataset;
  }
  return nullptr;
}

/*
 * Read a client's request, respond and close the connection
 */
void handle_client(std::int32_t conn_sfd, sqlite3 *db, Embedder &embedder,
                   Views &views) {
  // Read client contents
  Request request;
  if (!read_request(conn_sfd, request)) {
    send_response(conn_sfd, "400 Bad Request",
                  R"({"error":"Invalid request"})");
    close(conn_sfd);
    return;
  }

  // Parse path
  std::string path = request.path.substr(0, request.path.find('?'));
  std::string name; // ex: github, hackmit/2018, yc/winter-2021
  if (path.starts_with("/datasets/"))
    name = path.substr(10);
  bool is_embed = name.ends_with("/embed");
  if (is_embed)
    name.resize(name.size() - 6); // remove /embed

  std::string part; // ex: 2018, winter-2021
  const Dataset *dataset = find_dataset(name, part);

  /****************************Request Handling****************************/
  try {
    if (request.method == "GET" && path == "/datasets") { // List datasets
      send_response(conn_sfd, "200 OK", list_datasets(db).dump());
    } else if (!dataset) {
      send_response(conn_sfd, "404 Not Found",
                    R"({"error":"Unknown dataset or route"})");
    } else if (request.method == "GET" && !is_embed) { // GET a dataset
      auto view = views.get(db, name, *dataset, part);
      send_response(conn_sfd, "200 OK", view->body + "}");
    } else if (request.method == "POST" && is_embed) { // Embed client's text
      // Parse text
      json body = json::parse(request.body, nullptr, false); // no exceptions
      std::string text;
      if (body.is_object() && body.contains("description") &&
          body["description"].is_string())
        text = body["description"];

      if (text.empty() || text.size() > 32768) {
        send_response(conn_sfd, "400 Bad Request",
                      R"({"error":"description must be 1-32768 bytes"})");
      } else {
        // Embed text and place it in the dataset
        torch::Tensor vector = embedder.embed(text);
        auto view = views.get(db, name, *dataset, part);
        send_response(conn_sfd, "200 OK",
                      views.embed_response(*view, vector, text));
      }
    } else { // Malformed request
      send_response(conn_sfd, "405 Method Not Allowed",
                    R"({"error":"Method not allowed"})");
    }
  } catch (const std::exception &e) {
    std::cerr << "Request failed: " << e.what() << "\n";
    send_response(conn_sfd, "500 Internal Server Error",
                  R"({"error":"Request failed"})");
  }

  // close
  close(conn_sfd);
}

int main() {
  std::signal(SIGPIPE, SIG_IGN); // Don't exit when a client hangs up early

  try {
    // Load model and database
    Embedder embedder;
    Database db = open_database();
    Views views(embedder);

    // Create (soon-to-be) listening socket
    std::int32_t listen_sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_sfd == -1) {
      std::cout << "Creation of the socket failed\n";
      return 1;
    }
    int reuse = 1; // Reuse port right after a restart
    setsockopt(listen_sfd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    // Bind to localhost + port (1026)
    std::uint16_t port = 1026;
    struct sockaddr_in server_addr;
    std::memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    server_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listen_sfd, (sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
      std::cout << "Bind failed with error: " << errno
                << "\n"; // ex: EADDRINUSE = 98
      return 1;
    }

    // Listen for connections on socket
    if (listen(listen_sfd, 64) == -1) {
      std::cout << "Listen failed with error: " << errno << "\n";
      return 1;
    }

    // Fetch and embed datasets in the background
    std::jthread sync(sync_datasets, std::ref(embedder), std::ref(views));

    std::cout << "Server running at http://127.0.0.1:" << port << "\n";

    // Server loop
    while (true) {
      std::int32_t conn_sfd = accept(listen_sfd, nullptr, nullptr);
      if (conn_sfd == -1)
        continue;

      // Give up on clients that stall for 5 seconds
      struct timeval timeout = {5, 0};
      setsockopt(conn_sfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
      setsockopt(conn_sfd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

      // Handle on own thread, embedding is slow and would block other clients
      std::thread(handle_client, conn_sfd, db.get(), std::ref(embedder),
                  std::ref(views))
          .detach();
    }
  } catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
  }
}
