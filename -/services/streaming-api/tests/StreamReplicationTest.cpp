#include <gtest/gtest.h>
#include <httplib.h>

#include <atomic>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

#include "StreamReplication.hpp"

namespace fs = std::filesystem;
namespace rep = tecflix::streaming::replication;

namespace {

// Carpeta temporal que se borra al terminar cada prueba.
class TempDir {
public:
    TempDir() {
        path_ = fs::temp_directory_path() / ("tecflix-stream-" + std::to_string(counter_++) + "-" + std::to_string(::getpid()));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path_, ec); }
    const fs::path& path() const { return path_; }
private:
    static inline std::atomic<int> counter_{0};
    fs::path path_;
};

void writeFile(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << content;
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

const std::string kUpload = "11111111-1111-1111-1111-111111111111";
const std::string kToken = "tokentokentokentokentokentokentoken1";

// Nodo par de mentira: guarda lo que recibe y permite forzar errores.
class FakePeer {
public:
    FakePeer() {
        server_.Put(R"(/api/v1/internal/replication/uploads/([0-9a-f-]{36})/files/([A-Za-z0-9_.~-]+))",
                    [this](const httplib::Request& req, httplib::Response& res) {
            std::lock_guard lock(mutex_);
            order_.push_back("file:" + req.matches[2].str());
            files_[req.matches[2].str()] = req.body;
            authHeader_ = req.get_header_value("Authorization");
            res.status = failFiles_ ? 500 : 204;
        });
        server_.Put(R"(/api/v1/internal/replication/uploads/([0-9a-f-]{36}))",
                    [this](const httplib::Request& req, httplib::Response& res) {
            std::lock_guard lock(mutex_);
            order_.push_back("session");
            session_ = req.body;
            res.status = failSession_ ? 500 : 204;
        });
        server_.Delete(R"(/api/v1/internal/replication/videos/([0-9a-f-]{36}))",
                       [this](const httplib::Request& req, httplib::Response& res) {
            std::lock_guard lock(mutex_);
            deleted_ = req.matches[1].str();
            res.status = failDelete_ ? 500 : 204;
        });
        port_ = server_.bind_to_any_port("127.0.0.1");
        thread_ = std::thread([this] { server_.listen_after_bind(); });
        server_.wait_until_ready();
    }
    ~FakePeer() { server_.stop(); thread_.join(); }
    int port() const { return port_; }
    std::mutex mutex_;
    std::vector<std::string> order_;
    std::map<std::string, std::string> files_;
    std::string session_, deleted_, authHeader_;
    bool failFiles_ = false, failSession_ = false, failDelete_ = false;
private:
    httplib::Server server_;
    std::thread thread_;
    int port_ = 0;
};

int freePortNobodyListensOn() {
    httplib::Server s;
    const int port = s.bind_to_any_port("127.0.0.1");
    s.stop();
    return port;
}

void makeVideoFiles(const fs::path& root) {
    const auto dir = root / "uploads" / kUpload;
    writeFile(dir / "dash" / "manifest.mpd", "<MPD/>");
    writeFile(dir / "dash" / "chunk-stream0-00001.m4s", std::string(5000, 'x'));
    writeFile(dir / "thumbnail.jpg", "jpg");
    writeFile(dir / "original.bin", "original");
}

}  // namespace

TEST(SafeRelativePathTest, AcceptsOnlyThumbnailAndDashFiles) {
    EXPECT_TRUE(rep::safeRelativePath("thumbnail.jpg"));
    EXPECT_TRUE(rep::safeRelativePath("dash/manifest.mpd"));
    EXPECT_TRUE(rep::safeRelativePath("dash/chunk-stream0-00001.m4s"));
    EXPECT_FALSE(rep::safeRelativePath(""));
    EXPECT_FALSE(rep::safeRelativePath("original.bin"));
    EXPECT_FALSE(rep::safeRelativePath("dash/"));
    EXPECT_FALSE(rep::safeRelativePath("dash/.."));
    EXPECT_FALSE(rep::safeRelativePath("dash/."));
    EXPECT_FALSE(rep::safeRelativePath("dash/../x"));
    EXPECT_FALSE(rep::safeRelativePath("dash/a..b"));
    EXPECT_FALSE(rep::safeRelativePath("dash/a/b"));
    EXPECT_FALSE(rep::safeRelativePath("dash/con espacio"));
    EXPECT_FALSE(rep::safeRelativePath("/etc/passwd"));
    EXPECT_FALSE(rep::safeRelativePath("dash/" + std::string(129, 'a')));
}

TEST(PlayableFilesTest, ListsDashFilesAndThumbnailButNotTheOriginal) {
    TempDir tmp;
    makeVideoFiles(tmp.path());
    writeFile(tmp.path() / "uploads" / kUpload / "dash" / "raro nombre.txt", "x");  // nombre no seguro: se ignora
    fs::create_directories(tmp.path() / "uploads" / kUpload / "dash" / "subcarpeta");
    const auto files = rep::playableFiles(tmp.path() / "uploads" / kUpload);
    EXPECT_EQ(files, (std::vector<std::string>{"dash/chunk-stream0-00001.m4s", "dash/manifest.mpd", "thumbnail.jpg"}));
}

TEST(PlayableFilesTest, EmptyWhenThereIsNothing) {
    TempDir tmp;
    EXPECT_TRUE(rep::playableFiles(tmp.path() / "no-existe").empty());
}

TEST(StoreFileTest, WritesAtomicallyAndOverwrites) {
    TempDir tmp;
    ASSERT_TRUE(rep::storeFile(tmp.path(), kUpload, "dash/manifest.mpd", "uno"));
    ASSERT_TRUE(rep::storeFile(tmp.path(), kUpload, "dash/manifest.mpd", "dos"));
    EXPECT_EQ(readFile(tmp.path() / "uploads" / kUpload / "dash" / "manifest.mpd"), "dos");
    EXPECT_FALSE(fs::exists(tmp.path() / "uploads" / kUpload / "dash" / "manifest.mpd.tmp"));
    ASSERT_TRUE(rep::storeFile(tmp.path(), kUpload, "thumbnail.jpg", "img"));
    EXPECT_EQ(readFile(tmp.path() / "uploads" / kUpload / "thumbnail.jpg"), "img");
}

TEST(StoreFileTest, RejectsUnsafePathsWithoutWriting) {
    TempDir tmp;
    EXPECT_FALSE(rep::storeFile(tmp.path(), kUpload, "../../fuera", "x"));
    EXPECT_FALSE(rep::storeFile(tmp.path(), kUpload, "original.bin", "x"));
    EXPECT_FALSE(fs::exists(tmp.path() / "uploads"));
}

TEST(StoreFileTest, FailsWhenTheTargetCannotBeCreated) {
    TempDir tmp;
    writeFile(tmp.path() / "uploads", "esto es un archivo, no una carpeta");
    EXPECT_FALSE(rep::storeFile(tmp.path(), kUpload, "dash/manifest.mpd", "x"));
}

TEST(DecodeRelTest, TildeBecomesSlash) {
    EXPECT_EQ(rep::decodeRel("dash~manifest.mpd"), "dash/manifest.mpd");
    EXPECT_EQ(rep::decodeRel("thumbnail.jpg"), "thumbnail.jpg");
}

TEST(TokenMatchesTest, ComparesTheWholeBearerHeader) {
    EXPECT_TRUE(rep::tokenMatches("Bearer " + kToken, kToken));
    EXPECT_FALSE(rep::tokenMatches("Bearer " + kToken + "x", kToken));
    EXPECT_FALSE(rep::tokenMatches("Bearer otro", kToken));
    EXPECT_FALSE(rep::tokenMatches(kToken, kToken));
    EXPECT_FALSE(rep::tokenMatches("", kToken));
    std::string wrong = "Bearer " + kToken;
    wrong.back() = 'X';
    EXPECT_FALSE(rep::tokenMatches(wrong, kToken));
}

TEST(PeerClientTest, WithoutPeerEverythingIsANoOp) {
    rep::PeerClient none;
    EXPECT_FALSE(none.enabled());
    TempDir tmp;
    EXPECT_TRUE(none.pushVideo(tmp.path(), kUpload, nlohmann::json::object()));
    EXPECT_TRUE(none.pushDelete(kUpload));
    EXPECT_FALSE(rep::PeerClient("127.0.0.1", 0, kToken).enabled());
    EXPECT_FALSE(rep::PeerClient("", 80, kToken).enabled());
}

TEST(PeerClientTest, PushesPlayableFilesFirstAndTheSessionLast) {
    TempDir tmp;
    makeVideoFiles(tmp.path());
    FakePeer peer;
    rep::PeerClient client("127.0.0.1", peer.port(), kToken);
    ASSERT_TRUE(client.enabled());
    ASSERT_TRUE(client.pushVideo(tmp.path(), kUpload, nlohmann::json{{"uploadId", kUpload}, {"status", "ready"}}));
    std::lock_guard lock(peer.mutex_);
    ASSERT_EQ(peer.order_.size(), 4u);
    EXPECT_EQ(peer.order_.back(), "session");
    EXPECT_EQ(peer.files_.at("dash~chunk-stream0-00001.m4s"), std::string(5000, 'x'));
    EXPECT_EQ(peer.files_.at("dash~manifest.mpd"), "<MPD/>");
    EXPECT_EQ(peer.files_.at("thumbnail.jpg"), "jpg");
    EXPECT_EQ(peer.files_.count("original.bin"), 0u);
    EXPECT_EQ(peer.authHeader_, "Bearer " + kToken);
    EXPECT_EQ(nlohmann::json::parse(peer.session_)["status"], "ready");
}

TEST(PeerClientTest, FailsWhenThePeerRejectsAFileAndDoesNotSendTheSession) {
    TempDir tmp;
    makeVideoFiles(tmp.path());
    FakePeer peer;
    peer.failFiles_ = true;
    rep::PeerClient client("127.0.0.1", peer.port(), kToken);
    EXPECT_FALSE(client.pushVideo(tmp.path(), kUpload, nlohmann::json::object()));
    std::lock_guard lock(peer.mutex_);
    EXPECT_TRUE(peer.session_.empty());
}

TEST(PeerClientTest, FailsWhenThePeerRejectsTheSession) {
    TempDir tmp;
    makeVideoFiles(tmp.path());
    FakePeer peer;
    peer.failSession_ = true;
    rep::PeerClient client("127.0.0.1", peer.port(), kToken);
    EXPECT_FALSE(client.pushVideo(tmp.path(), kUpload, nlohmann::json::object()));
}

TEST(PeerClientTest, FailsWhenThePeerIsDown) {
    TempDir tmp;
    makeVideoFiles(tmp.path());
    rep::PeerClient client("127.0.0.1", freePortNobodyListensOn(), kToken);
    EXPECT_FALSE(client.pushVideo(tmp.path(), kUpload, nlohmann::json::object()));
    EXPECT_FALSE(client.pushDelete(kUpload));
}

TEST(PeerClientTest, SendsTheSessionEvenWithoutFilesToTheUnreadableCase) {
    TempDir tmp;  // sin archivos: solo se envia la sesion
    FakePeer peer;
    rep::PeerClient client("127.0.0.1", peer.port(), kToken);
    EXPECT_TRUE(client.pushVideo(tmp.path(), kUpload, nlohmann::json::object()));
    std::lock_guard lock(peer.mutex_);
    EXPECT_EQ(peer.order_, (std::vector<std::string>{"session"}));
}

TEST(PeerClientTest, DeleteIsForwardedAndItsFailureReported) {
    FakePeer peer;
    rep::PeerClient client("127.0.0.1", peer.port(), kToken);
    EXPECT_TRUE(client.pushDelete("22222222-2222-2222-2222-222222222222"));
    {
        std::lock_guard lock(peer.mutex_);
        EXPECT_EQ(peer.deleted_, "22222222-2222-2222-2222-222222222222");
        peer.failDelete_ = true;
    }
    EXPECT_FALSE(client.pushDelete("22222222-2222-2222-2222-222222222222"));
}
