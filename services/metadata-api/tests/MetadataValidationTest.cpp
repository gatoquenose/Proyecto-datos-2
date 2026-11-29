#include <gtest/gtest.h>

#include <regex>

#include "MetadataValidation.hpp"
#include "tecflix/auth/Base64Url.hpp"

using namespace tecflix::metadata::detail;
namespace http = boost::beast::http;

namespace {

Json validCreate() {
    return Json{{"title", "Mi video"}, {"description", "desc"}, {"author", "ana"}, {"topic", "musica"},
                {"tags", Json::array({"a", "b"})}, {"visibility", "public"}, {"sizeBytes", 1024}};
}

Request makeRequest(unsigned version = 11, bool keepAlive = true) {
    Request r{http::verb::get, "/", version};
    r.keep_alive(keepAlive);
    return r;
}

std::string encodeCursor(const Json& j) {
    const auto text = j.dump();
    return tecflix::auth::base64UrlEncode(std::string_view(text));
}

Json validCursor() {
    return Json{{"v", 1}, {"sortBy", "uploadedAt"}, {"key", "2026-01-01T00:00:00Z"}, {"id", "abc"},
                {"owner", "ana"}, {"subject", "ana"}, {"q", ""}, {"order", "desc"}};
}

}  // namespace

TEST(RespondTest, BuildsJsonResponses) {
    const auto request = makeRequest(11, true);
    const auto ok = respond(request, http::status::ok, Json{{"a", 1}});
    EXPECT_EQ(ok.result(), http::status::ok);
    EXPECT_EQ(ok.body(), R"({"a":1})");
    EXPECT_EQ(ok[http::field::content_type], "application/json");
    EXPECT_TRUE(ok.keep_alive());
    const auto closing = respond(makeRequest(11, false), http::status::ok, Json::object());
    EXPECT_FALSE(closing.keep_alive());
}

TEST(RespondTest, NoContentHasNoBody) {
    const auto none = respond(makeRequest(), http::status::no_content, Json{{"x", 1}});
    EXPECT_TRUE(none.body().empty());
}

TEST(ErrorTest, UsesTheContractShape) {
    const auto r = error(makeRequest(), http::status::bad_request, "BAD", "mensaje");
    const auto body = Json::parse(r.body());
    EXPECT_EQ(r.result(), http::status::bad_request);
    EXPECT_EQ(body["code"], "BAD");
    EXPECT_EQ(body["message"], "mensaje");
    EXPECT_TRUE(body["details"].is_object());
    EXPECT_EQ(body["traceId"], "");
}

TEST(ValidIdTest, AcceptsLegacyHexAndUuid) {
    EXPECT_TRUE(valid_id("0123456789abcdef01234567"));
    EXPECT_TRUE(valid_id("0123456789ABCDEF01234567"));
    EXPECT_TRUE(valid_id("123e4567-e89b-12d3-a456-426614174000"));
}

TEST(ValidIdTest, RejectsMalformedIds) {
    EXPECT_FALSE(valid_id(""));
    EXPECT_FALSE(valid_id("abc"));
    EXPECT_FALSE(valid_id("0123456789abcdef0123456g"));
    EXPECT_FALSE(valid_id("123e4567-e89b-12d3-a456-42661417400"));
    EXPECT_FALSE(valid_id("123e4567ae89b-12d3-a456-426614174000"));
    EXPECT_FALSE(valid_id("123e4567-e89b-12d3-a456-42661417400g"));
}

TEST(PercentDecodeTest, DecodesEscapesAndPlus) {
    EXPECT_EQ(percent_decode("a%20b+c").value(), "a b c");
    EXPECT_EQ(percent_decode("%41%4a%6b").value(), "AJk");
    EXPECT_EQ(percent_decode("%C3%A1").value(), "\xC3\xA1");
    EXPECT_EQ(percent_decode("").value(), "");
}

TEST(PercentDecodeTest, RejectsBrokenEscapes) {
    EXPECT_FALSE(percent_decode("%"));
    EXPECT_FALSE(percent_decode("%4"));
    EXPECT_FALSE(percent_decode("%zz"));
    EXPECT_FALSE(percent_decode("abc%2"));
}

TEST(ParseQueryTest, ParsesPairs) {
    const auto q = parse_query("a=1&b=hola%20mundo&c=");
    ASSERT_TRUE(q);
    EXPECT_EQ(q->at("a"), "1");
    EXPECT_EQ(q->at("b"), "hola mundo");
    EXPECT_EQ(q->at("c"), "");
    EXPECT_TRUE(parse_query("")->empty());
}

TEST(ParseQueryTest, RejectsInvalidQueries) {
    EXPECT_FALSE(parse_query("a"));
    EXPECT_FALSE(parse_query("a=1&&b=2"));
    EXPECT_FALSE(parse_query("a=1&a=2"));
    EXPECT_FALSE(parse_query("a=%zz"));
    EXPECT_FALSE(parse_query("%zz=1"));
}

TEST(NowUtcTest, UsesTheIsoFormat) {
    const auto now = now_utc();
    EXPECT_TRUE(std::regex_match(now, std::regex(R"(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z)"))) << now;
    EXPECT_TRUE(valid_iso_date(now));
}

TEST(ValidIsoDateTest, AcceptsAndRejects) {
    EXPECT_TRUE(valid_iso_date("2026-11-30T10:00:00Z"));
    EXPECT_TRUE(valid_iso_date("2026-11-30T10:00:00.123Z"));
    EXPECT_TRUE(valid_iso_date("2026-11-30T10:00:00-06:00"));
    EXPECT_FALSE(valid_iso_date("2026-11-30"));
    EXPECT_FALSE(valid_iso_date("2026-11-30 10:00:00Z"));
    EXPECT_FALSE(valid_iso_date("ayer"));
    EXPECT_FALSE(valid_iso_date("2026-11-30T10:00:00"));
}

TEST(ValidPatchTest, VisibilityOnly) {
    EXPECT_TRUE(valid_patch(Json{{"visibility", "private"}}, true));
    EXPECT_TRUE(valid_patch(Json{{"visibility", "public"}}, true));
    EXPECT_FALSE(valid_patch(Json{{"visibility", "otro"}}, true));
    EXPECT_FALSE(valid_patch(Json{{"visibility", 1}}, true));
    EXPECT_FALSE(valid_patch(Json{{"visibility", "public"}, {"title", "x"}}, true));
    EXPECT_FALSE(valid_patch(Json{{"title", "x"}}, true));
}

TEST(ValidPatchTest, FullPatch) {
    EXPECT_TRUE(valid_patch(Json{{"title", "nuevo"}, {"description", ""}, {"author", "a"}, {"topic", "t"},
                                 {"tags", Json::array({"x"})}, {"uploadedAt", "2026-01-01T00:00:00Z"}}, false));
}

TEST(ValidPatchTest, RejectsInvalidPatches) {
    EXPECT_FALSE(valid_patch(Json::array(), false));
    EXPECT_FALSE(valid_patch(Json::object(), false));
    EXPECT_FALSE(valid_patch(Json{{"desconocido", "x"}}, false));
    EXPECT_FALSE(valid_patch(Json{{"title", ""}}, false));
    EXPECT_FALSE(valid_patch(Json{{"title", 5}}, false));
    EXPECT_FALSE(valid_patch(Json{{"title", std::string(201, 'a')}}, false));
    EXPECT_FALSE(valid_patch(Json{{"description", std::string(5001, 'a')}}, false));
    EXPECT_FALSE(valid_patch(Json{{"topic", std::string(101, 'a')}}, false));
    EXPECT_FALSE(valid_patch(Json{{"uploadedAt", "mal"}}, false));
    EXPECT_FALSE(valid_patch(Json{{"tags", "no-es-lista"}}, false));
    EXPECT_FALSE(valid_patch(Json{{"tags", Json(31, "x")}}, false));
    EXPECT_FALSE(valid_patch(Json{{"tags", Json::array({1})}}, false));
    EXPECT_FALSE(valid_patch(Json{{"tags", Json::array({std::string(51, 'a')})}}, false));
}

TEST(ValidCreateTest, AcceptsAValidBodyWithAndWithoutUploadedAt) {
    auto body = validCreate();
    EXPECT_TRUE(valid_create(body));
    body["uploadedAt"] = "2026-01-01T00:00:00Z";
    EXPECT_TRUE(valid_create(body));
}

TEST(ValidCreateTest, RejectsWrongShapes) {
    EXPECT_FALSE(valid_create(Json::array()));
    auto missing = validCreate();
    missing.erase("topic");
    EXPECT_FALSE(valid_create(missing));
    auto extra = validCreate();
    extra["uploadedAt"] = "2026-01-01T00:00:00Z";
    extra["otro"] = 1;
    EXPECT_FALSE(valid_create(extra));
    auto unknown = validCreate();
    unknown.erase("topic");
    unknown["otro"] = "x";
    unknown["uploadedAt"] = "2026-01-01T00:00:00Z";
    EXPECT_FALSE(valid_create(unknown));
}

TEST(ValidCreateTest, RejectsWrongFieldValues) {
    auto make = [](const char* key, Json value) { auto b = validCreate(); b[key] = std::move(value); return b; };
    EXPECT_FALSE(valid_create(make("visibility", "otro")));
    EXPECT_FALSE(valid_create(make("visibility", 1)));
    EXPECT_FALSE(valid_create(make("sizeBytes", 0)));
    EXPECT_FALSE(valid_create(make("sizeBytes", -5)));
    EXPECT_FALSE(valid_create(make("sizeBytes", 1.5)));
    EXPECT_FALSE(valid_create(make("sizeBytes", "10")));
    EXPECT_FALSE(valid_create(make("sizeBytes", std::numeric_limits<std::uint64_t>::max())));
    EXPECT_FALSE(valid_create(make("title", "")));
    EXPECT_FALSE(valid_create(make("title", 7)));
    EXPECT_FALSE(valid_create(make("title", std::string(201, 'a'))));
    EXPECT_FALSE(valid_create(make("description", 7)));
    EXPECT_FALSE(valid_create(make("description", std::string(5001, 'a'))));
    EXPECT_FALSE(valid_create(make("author", 7)));
    EXPECT_FALSE(valid_create(make("author", std::string(201, 'a'))));
    EXPECT_FALSE(valid_create(make("topic", 7)));
    EXPECT_FALSE(valid_create(make("topic", std::string(101, 'a'))));
    EXPECT_FALSE(valid_create(make("tags", "x")));
    EXPECT_FALSE(valid_create(make("tags", Json(31, "x"))));
    EXPECT_FALSE(valid_create(make("tags", Json::array({3}))));
    EXPECT_FALSE(valid_create(make("tags", Json::array({std::string(51, 'a')}))));
}

TEST(ValidCreateTest, RejectsBadUploadedAt) {
    auto body = validCreate();
    body["uploadedAt"] = "mañana";
    EXPECT_FALSE(valid_create(body));
    body["uploadedAt"] = 5;
    EXPECT_FALSE(valid_create(body));
    body["uploadedAt"] = std::string(41, '2');
    EXPECT_FALSE(valid_create(body));
}

TEST(Uuid4Test, HasTheV4Format) {
    const auto id = uuid_v4();
    EXPECT_TRUE(std::regex_match(id, std::regex("[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}"))) << id;
    EXPECT_TRUE(valid_id(id));
    EXPECT_NE(uuid_v4(), uuid_v4());
}

TEST(DecodeCursorTest, AcceptsAValidCursor) {
    const auto decoded = decode_cursor(encodeCursor(validCursor()));
    ASSERT_TRUE(decoded);
    EXPECT_EQ((*decoded)["id"], "abc");
}

TEST(DecodeCursorTest, RejectsInvalidCursors) {
    EXPECT_FALSE(decode_cursor(std::string(4097, 'a')));
    EXPECT_FALSE(decode_cursor("***"));
    EXPECT_FALSE(decode_cursor(tecflix::auth::base64UrlEncode(std::string_view("no es json"))));
    EXPECT_FALSE(decode_cursor(tecflix::auth::base64UrlEncode(std::string_view("[1,2]"))));
    for (const char* key : {"v", "sortBy", "key", "id", "owner", "subject", "q", "order"}) {
        auto missing = validCursor();
        missing.erase(key);
        EXPECT_FALSE(decode_cursor(encodeCursor(missing))) << key;
    }
    auto wrongVersion = validCursor();
    wrongVersion["v"] = 2;
    EXPECT_FALSE(decode_cursor(encodeCursor(wrongVersion)));
    auto wrongType = validCursor();
    wrongType["id"] = 5;
    EXPECT_FALSE(decode_cursor(encodeCursor(wrongType)));
}
