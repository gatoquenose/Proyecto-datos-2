// Replicacion de archivos de video entre nodos (V2, SPOF).
// Cuando un video queda "ready" en este nodo, sus archivos reproducibles (dash/ y
// thumbnail.jpg) se copian al nodo par por HTTP con el token de servicio. La sesion
// (JSON) se envia al final: el par solo marca el video como reproducible cuando ya
// tiene todos los archivos. El original (original.bin) NO se replica: no se reproduce.
#pragma once

#include <httplib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tecflix::streaming::replication {

namespace fs = std::filesystem;

inline constexpr std::string_view kBase = "/api/v1/internal/replication";

// Solo se aceptan "thumbnail.jpg" o "dash/<nombre>" con caracteres seguros.
inline bool safeRelativePath(const std::string& rel) {
    auto okName = [](const std::string& name) {
        if (name.empty() || name.size() > 128 || name == "." || name == ".." ||
            name.find("..") != std::string::npos) return false;
        return std::all_of(name.begin(), name.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '.' || c == '-';
        });
    };
    if (rel == "thumbnail.jpg") return true;
    constexpr std::string_view prefix = "dash/";
    return rel.compare(0, prefix.size(), prefix) == 0 && okName(rel.substr(prefix.size()));
}

// Archivos reproducibles de una subida, como rutas relativas con '/'.
inline std::vector<std::string> playableFiles(const fs::path& uploadDir) {
    std::vector<std::string> files;
    std::error_code ec;
    if (fs::is_regular_file(uploadDir / "thumbnail.jpg", ec)) files.emplace_back("thumbnail.jpg");
    if (fs::is_directory(uploadDir / "dash", ec)) {
        for (const auto& entry : fs::directory_iterator(uploadDir / "dash", ec)) {
            if (!entry.is_regular_file()) continue;
            const auto rel = "dash/" + entry.path().filename().string();
            if (safeRelativePath(rel)) files.push_back(rel);
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

class PeerClient {
public:
    PeerClient() = default;
    PeerClient(std::string host, int port, std::string token)
        : host_(std::move(host)), port_(port), token_(std::move(token)) {}

    bool enabled() const { return !host_.empty() && port_ > 0; }

    // Copia archivos y, al final, la sesion. Devuelve true solo si todo llego.
    bool pushVideo(const fs::path& root, const std::string& uploadId, const nlohmann::json& session) const {
        if (!enabled()) return true;
        const auto dir = root / "uploads" / uploadId;
        for (const auto& rel : playableFiles(dir)) {
            std::ifstream in(dir / fs::path(rel), std::ios::binary);
            if (!in) return false;
            std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            auto client = make(30);
            auto r = client.Put(std::string(kBase) + "/uploads/" + uploadId + "/files/" + encode(rel),
                                headers(), body, "application/octet-stream");
            if (!r || r->status != 204) return false;
        }
        auto client = make(10);
        auto r = client.Put(std::string(kBase) + "/uploads/" + uploadId, headers(), session.dump(), "application/json");
        return r && r->status == 204;
    }

    bool pushDelete(const std::string& videoId) const {
        if (!enabled()) return true;
        auto client = make(10);
        auto r = client.Delete(std::string(kBase) + "/videos/" + videoId, headers());
        return r && r->status == 204;
    }

private:
    std::string host_;
    int port_ = 0;
    std::string token_;

    httplib::Client make(int readSeconds) const {
        httplib::Client client(host_, port_);
        client.set_connection_timeout(2);
        client.set_read_timeout(readSeconds);
        client.set_write_timeout(readSeconds);
        return client;
    }
    httplib::Headers headers() const { return {{"Authorization", "Bearer " + token_}}; }
    static std::string encode(const std::string& rel) {
        // La ruta es "dash/<nombre>" o "thumbnail.jpg": se envia con '~' en lugar de '/'.
        std::string out = rel;
        std::replace(out.begin(), out.end(), '/', '~');
        return out;
    }
};

inline std::string decodeRel(std::string value) {
    std::replace(value.begin(), value.end(), '~', '/');
    return value;
}

// Guarda un archivo recibido del par de forma atomica (temporal + renombrar).
inline bool storeFile(const fs::path& root, const std::string& uploadId, const std::string& rel,
                      const std::string& body) {
    if (!safeRelativePath(rel)) return false;
    try {
        const auto target = root / "uploads" / uploadId / fs::path(rel);
        fs::create_directories(target.parent_path());
        auto temp = target;
        temp += ".tmp";
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            out.write(body.data(), static_cast<std::streamsize>(body.size()));
            if (!out.good()) return false;
        }
        std::error_code ec;
        fs::remove(target, ec);
        fs::rename(temp, target);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

inline bool tokenMatches(const std::string& header, const std::string& token) {
    const std::string expected = "Bearer " + token;
    if (header.size() != expected.size()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < header.size(); ++i)
        diff |= static_cast<unsigned char>(header[i] ^ expected[i]);
    return diff == 0;
}

} // namespace tecflix::streaming::replication
