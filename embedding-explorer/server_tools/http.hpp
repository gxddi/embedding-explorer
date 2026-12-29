#ifndef EXPLORER_HTTP_HPP
#define EXPLORER_HTTP_HPP

#include <algorithm> // min
#include <cctype>    // tolower
#include <cerrno>    // errno
#include <charconv>  // from_chars
#include <sstream>   // istringstream
#include <string>

#include <sys/socket.h> // C sockets

struct Request {
  std::string method; // ex: GET, POST
  std::string path;   // ex: /datasets/github
  std::string body;
};

/*
 * Read an HTTP/1.1 request from client, returns false if it's malformed
 */
inline bool read_request(int conn_sfd, Request &request) {
  constexpr size_t header_limit = 8192, body_limit = 65536;

  // Read until the empty line after the headers
  std::string data;
  char buffer[4096];
  size_t end;
  while ((end = data.find("\r\n\r\n")) == std::string::npos) {
    if (data.size() > header_limit)
      return false;
    ssize_t read_len = recv(conn_sfd, buffer, sizeof(buffer), 0);
    if (read_len < 0 && errno == EINTR) // Interrupted, try again
      continue;
    if (read_len <= 0)
      return false;
    data.append(buffer, read_len);
  }
  if (end > header_limit)
    return false;

  // Parse first line
  std::istringstream headers(data.substr(0, end));
  std::string line, version, extra;
  std::getline(headers, line);
  std::istringstream first(line); // ex: GET /datasets/github HTTP/1.1
  if (!(first >> request.method >> request.path >> version) || first >> extra ||
      version != "HTTP/1.1" || !request.path.starts_with('/'))
    return false;

  // Parse headers, only Content-Length is used
  size_t length = 0;
  bool has_length = false;
  while (std::getline(headers, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    size_t colon = line.find(':'); // Content-Length: 25
                                   //               ^
    if (colon == std::string::npos || colon == 0)
      return false;

    // Lowercase name
    std::string name = line.substr(0, colon);
    for (char &c : name) {
      c = std::tolower((unsigned char)c);
    }

    // Remove spaces around value
    std::string value = line.substr(colon + 1);
    size_t start = value.find_first_not_of(" \t");
    value = start == std::string::npos ? "" : value.substr(start);
    size_t last = value.find_last_not_of(" \t");
    if (last != std::string::npos)
      value.resize(last + 1);

    if (name == "transfer-encoding") { // Not supported
      return false;
    } else if (name == "content-length") {
      const char *value_end = value.data() + value.size();
      std::from_chars_result parsed =
          std::from_chars(value.data(), value_end, length);
      if (has_length || parsed.ec != std::errc() || parsed.ptr != value_end ||
          length > body_limit)
        return false;
      has_length = true;
    }
  }

  // Read rest of body
  request.body = data.substr(end + 4, length); // + 4 for \r\n\r\n
  while (request.body.size() < length) {
    size_t left = length - request.body.size();
    ssize_t read_len =
        recv(conn_sfd, buffer, std::min(sizeof(buffer), left), 0);
    if (read_len < 0 && errno == EINTR)
      continue;
    if (read_len <= 0)
      return false;
    request.body.append(buffer, read_len);
  }
  return request.method != "POST" || has_length;
}

/*
 * Construct and send json response
 */
// status -> ex: 200 OK
inline void send_response(int conn_sfd, const std::string &status,
                          const std::string &body) {
  // Construct response
  std::string response = "HTTP/1.1 " + status + "\r\n" +
                         "Content-Type: application/json\r\n" +
                         "Content-Length: " + std::to_string(body.size()) +
                         "\r\n" + "Connection: close\r\n\r\n" + body;

  // Send response buffer
  size_t sent = 0;
  while (sent < response.size()) {
    ssize_t send_len =
        send(conn_sfd, response.data() + sent, response.size() - sent, 0);
    if (send_len < 0 && errno == EINTR)
      continue;
    if (send_len <= 0)
      break;
    sent += send_len;
  }
}

#endif
