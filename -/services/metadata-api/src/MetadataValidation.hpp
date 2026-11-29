// Funciones puras de validacion y utilidades de Metadata (sin MongoDB), separadas de
// MetadataRoutes.hpp para poder probarlas con pruebas unitarias.
#pragma once

#include "tecflix_http.hpp"
#include "tecflix/auth/Base64Url.hpp"
#include "tecflix/auth/CryptoRuntime.hpp"
#include <nlohmann/json.hpp>
#include <sodium.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>

namespace tecflix::metadata::detail {

using Json = nlohmann::json;
using Request = http::request<http::string_body>;
using Response = http::response<http::string_body>;

inline Response respond(const Request& request, http::status status, Json body) {
    Response r{status, request.version()};
    r.set(http::field::content_type, "application/json");
    r.keep_alive(request.keep_alive());
    if (status != http::status::no_content) r.body() = body.dump();
    r.prepare_payload();
    return r;
}

inline Response error(const Request& request, http::status status,
                    const std::string& code, const std::string& message) {
    return respond(request, status, Json{{"code", code}, {"message", message},
                                        {"details", Json::object()}, {"traceId", ""}});
}

inline bool hex_char(char ch) {
    return std::isxdigit(static_cast<unsigned char>(ch)) != 0;
}

// Acepta IDs hexadecimales antiguos de 24 caracteres y UUID de 36 (contrato nuevo).
inline bool valid_id(std::string_view id) {
    if (id.size() == 24) return std::all_of(id.begin(), id.end(), hex_char);
    if (id.size() != 36) return false;
    for (std::size_t i = 0; i < id.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-') return false;
        } else if (!hex_char(id[i])) {
            return false;
        }
    }
    return true;
}

inline std::optional<std::string> percent_decode(std::string_view v) {
    std::string result;
    result.reserve(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '+') result.push_back(' ');
        else if (v[i] == '%') {
            if (i + 2 >= v.size() || !hex_char(v[i + 1]) || !hex_char(v[i + 2]))
                return std::nullopt;
            auto digit = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return c - 'A' + 10;
            };
            result.push_back(static_cast<char>(digit(v[i + 1]) * 16 + digit(v[i + 2])));
            i += 2;
        } else result.push_back(v[i]);
    }
    return result;
}

inline std::optional<std::map<std::string, std::string>> parse_query(std::string_view query) {
    std::map<std::string, std::string> result;
    while (!query.empty()) {
        const auto pos = query.find('&');
        const auto part = query.substr(0, pos);
        const auto eq = part.find('=');
        if (part.empty() || eq == std::string_view::npos) return std::nullopt;
        auto key = percent_decode(part.substr(0, eq));
        auto val = percent_decode(part.substr(eq + 1));
        if (!key || !val || !result.emplace(*key, *val).second) return std::nullopt;
        if (pos == std::string_view::npos) break;
        query.remove_prefix(pos + 1);
    }
    return result;
}

inline std::string now_utc() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t raw = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &raw);
#else
    gmtime_r(&raw, &utc);
#endif
    std::ostringstream os;
    os << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return os.str();
}

inline bool valid_iso_date(const std::string& s) {
    static const std::regex re(
        R"(^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}([.][0-9]+)?(Z|[+-][0-9]{2}:[0-9]{2})$)");
    return std::regex_match(s, re);
}

inline bool valid_patch(const Json& j, bool visibility_only) {
    if (!j.is_object() || j.empty()) return false;
    if (visibility_only) {
        return j.size() == 1 && j.contains("visibility") &&
            j["visibility"].is_string() &&
            (j["visibility"] == "public" || j["visibility"] == "private");
    }
    for (auto it = j.begin(); it != j.end(); ++it) {
        const std::string name = it.key();
        const auto& value = it.value();
        if (name == "tags") {
            if (!value.is_array() || value.size() > 30) return false;
            for (const auto& tag : value) {
                if (!tag.is_string() || tag.get<std::string>().size() > 50) return false;
            }
            continue;
        }
        std::size_t max_size = 0;
        if (name == "title" || name == "author") max_size = 200;
        else if (name == "description") max_size = 5000;
        else if (name == "topic") max_size = 100;
        else if (name == "uploadedAt") max_size = 40;
        else return false;
        if (!value.is_string()) return false;
        const auto str_value = value.get<std::string>();
        if (str_value.size() > max_size) return false;
        if (name == "title" && str_value.empty()) return false;
        if (name == "uploadedAt" && !valid_iso_date(str_value)) return false;
    }
    return true;
}

inline bool valid_create(const Json& j) {
    if (!j.is_object() || j.size() < 7 || j.size() > 8) return false;
    for (const auto& required : {"title", "description", "author", "topic", "tags", "visibility", "sizeBytes"}) {
        if (!j.contains(required)) return false;
    }
    for (auto it = j.begin(); it != j.end(); ++it) {
        const auto key = it.key();
        if (key != "title" && key != "description" && key != "author" &&
            key != "topic" && key != "tags" && key != "visibility" &&
            key != "uploadedAt" && key != "sizeBytes") return false;
    }
    if (!j["visibility"].is_string() ||
        (j["visibility"] != "public" && j["visibility"] != "private")) return false;
    if (!j["sizeBytes"].is_number_integer() || j["sizeBytes"] <= 0 ||
        (j["sizeBytes"].is_number_unsigned() &&
        j["sizeBytes"].get<std::uint64_t>() >
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))) return false;
    if (!j["title"].is_string() || j["title"].get<std::string>().empty() ||
        j["title"].get<std::string>().size() > 200) return false;
    if (!j["description"].is_string() || j["description"].get<std::string>().size() > 5000) return false;
    if (!j["author"].is_string() || j["author"].get<std::string>().size() > 200) return false;
    if (!j["topic"].is_string() || j["topic"].get<std::string>().size() > 100) return false;
    if (!j["tags"].is_array() || j["tags"].size() > 30) return false;
    for (const auto& tag : j["tags"]) {
        if (!tag.is_string() || tag.get<std::string>().size() > 50) return false;
    }
    if (j.contains("uploadedAt") &&
        (!j["uploadedAt"].is_string() ||
        j["uploadedAt"].get<std::string>().size() > 40 ||
        !valid_iso_date(j["uploadedAt"].get<std::string>()))) return false;
    return true;
}

inline std::string uuid_v4() {
    auth::ensureCryptoReady();
    std::array<unsigned char, 16> bytes{};
    randombytes_buf(bytes.data(), bytes.size());
    bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0F) | 0x40);
    bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3F) | 0x80);
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    id.reserve(36);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) id.push_back('-');
        id.push_back(hex[bytes[i] >> 4]);
        id.push_back(hex[bytes[i] & 0x0F]);
    }
    return id;
}

inline std::optional<Json> decode_cursor(std::string_view value) {
    if (value.size() > 4096) return std::nullopt;
    const auto decoded = auth::base64UrlDecode(value);
    if (!decoded) return std::nullopt;
    Json j = Json::parse(*decoded, nullptr, false);
    if (!j.is_object()) return std::nullopt;
    if (!j.contains("v") || !j["v"].is_number_integer() || j["v"] != 1 ||
        !j.contains("sortBy") || !j["sortBy"].is_string() ||
        !j.contains("key") || !j["key"].is_string() ||
        !j.contains("id") || !j["id"].is_string() ||
        !j.contains("owner") || !j["owner"].is_string() ||
        !j.contains("subject") || !j["subject"].is_string() ||
        !j.contains("q") || !j["q"].is_string() ||
        !j.contains("order") || !j["order"].is_string()) return std::nullopt;
    return j;
}

}  // namespace tecflix::metadata::detail
