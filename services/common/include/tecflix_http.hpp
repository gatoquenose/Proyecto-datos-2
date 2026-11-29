#pragma once

#include <boost/asio.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <cstdlib>
#include <iostream>
#include <string>
#include <functional>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif

namespace tecflix {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = asio::ip::tcp;

inline http::response<http::string_body> response_for(const http::request<http::string_body>& request) {
  http::response<http::string_body> response{http::status::not_found, request.version()};
  response.set(http::field::server, "tecflix-phase-a");
  response.set(http::field::content_type, "application/json");
  response.keep_alive(request.keep_alive());
  if (request.target() == "/health" || request.target() == "/ready") {
    response.result(http::status::ok);
    response.body() = R"({"status":"ok"})";
  } else {
    response.body() = R"({"error":"not found"})";
  }
  response.prepare_payload();
  return response;
}

using HttpHandler = std::function<
    http::response<http::string_body>(
        const http::request<http::string_body>&
    )
>;

namespace detail {

// Estado compartido con los hilos de conexion: sigue vivo aunque run_http_service termine.
struct ServerState {
  explicit ServerState(HttpHandler h, std::size_t max) : handler(std::move(h)), maxConnections(max) {}
  HttpHandler handler;
  std::size_t maxConnections;
  std::mutex mutex;
  std::condition_variable freed;
  std::size_t active = 0;
};

// Tiempo maximo que una conexion inactiva retiene su hilo.
inline void set_idle_timeout(tcp::socket& socket, int seconds) {
#ifdef _WIN32
  const DWORD ms = static_cast<DWORD>(seconds) * 1000;
  ::setsockopt(socket.native_handle(), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
#else
  timeval tv{};
  tv.tv_sec = seconds;
  ::setsockopt(socket.native_handle(), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
#endif
}

// Atiende una conexion: varias peticiones seguidas (keep-alive) hasta que el cliente cierre.
inline void serve_connection(tcp::socket socket, ServerState& state) {
  beast::error_code ec;
  set_idle_timeout(socket, 30);
  beast::flat_buffer buffer;
  for (;;) {
    http::request<http::string_body> request;
    http::read(socket, buffer, request, ec);
    if (ec) break;
    http::response<http::string_body> response;
    try {
      response = state.handler(request);
    } catch (const std::exception& error) {
      std::cerr << "error al atender la peticion: " << error.what() << '\n';
      response = http::response<http::string_body>{http::status::internal_server_error, request.version()};
      response.set(http::field::content_type, "application/json");
      response.body() = R"({"error":"internal error"})";
      response.keep_alive(false);
      response.prepare_payload();
    }
    const bool keep = request.keep_alive() && response.keep_alive();
    response.keep_alive(keep);
    http::write(socket, response, ec);
    if (ec || !keep) break;
  }
  beast::error_code ignored;
  socket.shutdown(tcp::socket::shutdown_both, ignored);
}

}  // namespace detail

// Un hilo por conexion, hasta METADATA_MAX_CONNECTIONS a la vez (por defecto 64).
// El manejador se llama desde varios hilos: debe ser seguro para uso concurrente.
inline int run_http_service(
    const char* service_name,
    unsigned short port = 8080,
    HttpHandler handler = response_for
) {
  try {
    std::size_t maxConnections = 64;
    if (const char* value = std::getenv("METADATA_MAX_CONNECTIONS"); value && *value) {
      const long parsed = std::strtol(value, nullptr, 10);
      if (parsed >= 1 && parsed <= 4096) maxConnections = static_cast<std::size_t>(parsed);
    }
    auto state = std::make_shared<detail::ServerState>(std::move(handler), maxConnections);
    asio::io_context context;
    tcp::acceptor acceptor{context, {tcp::v4(), port}};
    std::cout << service_name << " listening on " << port << " (hasta " << maxConnections << " conexiones)\n";
    for (;;) {
      tcp::socket socket{context};
      acceptor.accept(socket);
      {
        std::unique_lock lock(state->mutex);
        state->freed.wait(lock, [&] { return state->active < state->maxConnections; });
        ++state->active;
      }
      std::thread([state, socket = std::move(socket)]() mutable {
        detail::serve_connection(std::move(socket), *state);
        std::lock_guard lock(state->mutex);
        --state->active;
        state->freed.notify_one();
      }).detach();
    }
  } catch (const std::exception& error) {
    std::cerr << service_name << ": " << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
}  // namespace tecflix
