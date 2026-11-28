#include <gtest/gtest.h>
#include <httplib.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "FakeEnvironment.hpp"
#include "TempFile.hpp"
#include "TestClock.hpp"
#include "api/TracedRouter.hpp"
#include "config/Config.hpp"
#include "replication/HttpReplicaClient.hpp"
#include "replication/ReplicaClient.hpp"
#include "replication/ReplicaSynchronizer.hpp"
#include "replication/ReplicatedReservationRepository.hpp"
#include "replication/ReplicatedUserRepository.hpp"
#include "replication/ReplicationController.hpp"
#include "replication/ReplicationJson.hpp"
#include "replication/ReplicationSuppression.hpp"
#include "service/QuotaService.hpp"
#include "storage/BTree.hpp"
#include "storage/FileReservationRepository.hpp"
#include "storage/FileUserRepository.hpp"
#include "storage/LockedUserRepository.hpp"
#include "storage/MemoryPageStore.hpp"
#include "storage/UserFile.hpp"
#include "tecflix/telemetry/IHttpServerMetrics.hpp"

namespace tecflix::users {

using nlohmann::json;
using testing::TempFile;
using testing::TestClock;

namespace {

constexpr const char* kToken = "token-de-servicio-de-prueba-de-32-bytes-o-mas";
constexpr const char* kHost = "127.0.0.1";
constexpr const char* kBase = "/api/v1/internal/replication";
constexpr std::chrono::seconds kStart{1'800'000'000};
constexpr std::chrono::seconds kReservationLifetime{7200};
constexpr std::uint64_t kQuota = 5'000'000'000ULL;

const std::string kAliceId = "11111111-2222-4333-8444-555555555555";
const std::string kBobId = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
const std::string kReservationId = "99999999-8888-4777-8666-555555555555";

User makeUser(const std::string& id, const std::string& name) {
    User user;
    user.id = id;
    user.username = name;
    user.email = name + "@tec.cr";
    user.passwordHash = "$argon2id$hash-de-prueba";
    user.quotaBytes = kQuota;
    user.usedBytes = 0;
    return user;
}

Reservation makeReservation(const std::string& id, const std::string& userId, std::uint64_t bytes) {
    Reservation reservation;
    reservation.id = id;
    reservation.userId = userId;
    reservation.bytes = bytes;
    reservation.status = ReservationStatus::Active;
    reservation.createdAt = kStart.count();
    reservation.expiresAt = kStart.count() + kReservationLifetime.count();
    return reservation;
}

class FixedIds final : public IIdGenerator {
public:
    [[nodiscard]] std::string next() const override { return "trace-fijo"; }
};

// Anota lo que se le manda; puede simular un otro nodo caído.
class RecordingReplica final : public IReplicaClient {
public:
    bool pushUser(const User& user) override {
        users.push_back(user);
        return reachable;
    }
    bool pushUserRemoved(std::string_view userId) override {
        removed.emplace_back(userId);
        return reachable;
    }
    bool pushReservation(const Reservation& reservation) override {
        reservations.push_back(reservation);
        return reachable;
    }
    std::optional<ReplicaSnapshot> fetchSnapshot() override { return snapshot; }

    bool reachable = true;
    std::vector<User> users;
    std::vector<std::string> removed;
    std::vector<Reservation> reservations;
    std::optional<ReplicaSnapshot> snapshot;
};

// Un nodo de verdad: archivos, árbol B, decoradores de replicación y un servidor HTTP con los endpoints internos.
class Node {
public:
    explicit Node(const std::string& name)
        : usersTemp_("repl_users_" + name + ".dat"),
          reservationsTemp_("repl_res_" + name + ".dat"),
          usersFile_(usersTemp_.path()),
          userIndex_(userPages_),
          fileUsers_(usersFile_, userIndex_),
          locked_(fileUsers_),
          replicatedUsers_(locked_, link_),
          reservationIndex_(reservationPages_),
          fileReservations_(reservationsTemp_.path(), reservationIndex_),
          replicatedReservations_(fileReservations_, link_),
          quota_(replicatedUsers_, replicatedReservations_, clock_, kReservationLifetime),
          router_(server_, metrics_, ids_, "users-api"),
          controller_(replicatedUsers_, quota_, kToken, ids_) {
        controller_.registerRoutes(router_);
        port_ = server_.bind_to_any_port(kHost);
        thread_ = std::thread([this] { server_.listen_after_bind(); });
        server_.wait_until_ready();  // sin esto, detener el servidor enseguida no lo detiene
    }

    ~Node() {
        stop();
    }

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;
    Node(Node&&) = delete;
    Node& operator=(Node&&) = delete;

    void stop() {
        if (thread_.joinable()) {
            server_.stop();
            thread_.join();
        }
    }

    // El otro nodo a quien copiar (nullptr = sin réplica).
    void replicateTo(IReplicaClient* peer) { peer_ = peer; }

    [[nodiscard]] int port() const { return port_; }
    IUserRepository& users() { return replicatedUsers_; }
    IUserRepository& rawUsers() { return locked_; }
    QuotaService& quota() { return quota_; }
    IReservationRepository& reservations() { return replicatedReservations_; }

    // Este nodo se comporta como cliente de réplica hacia el otro.
    class Link final : public IReplicaClient {
    public:
        explicit Link(Node& owner) : owner_(owner) {}
        bool pushUser(const User& user) override { return owner_.peer_ != nullptr && owner_.peer_->pushUser(user); }
        bool pushUserRemoved(std::string_view id) override {
            return owner_.peer_ != nullptr && owner_.peer_->pushUserRemoved(id);
        }
        bool pushReservation(const Reservation& r) override {
            return owner_.peer_ != nullptr && owner_.peer_->pushReservation(r);
        }
        std::optional<ReplicaSnapshot> fetchSnapshot() override {
            return owner_.peer_ != nullptr ? owner_.peer_->fetchSnapshot() : std::nullopt;
        }

    private:
        Node& owner_;
    };

private:
    TempFile usersTemp_;
    TempFile reservationsTemp_;
    UserFile usersFile_;
    MemoryPageStore userPages_;
    BTree userIndex_;
    FileUserRepository fileUsers_;
    LockedUserRepository locked_;
    Link link_{*this};
    ReplicatedUserRepository replicatedUsers_;
    MemoryPageStore reservationPages_;
    BTree reservationIndex_;
    FileReservationRepository fileReservations_;
    ReplicatedReservationRepository replicatedReservations_;
    TestClock clock_{kStart};
    FixedIds ids_;
    tecflix::telemetry::NullHttpServerMetrics metrics_;
    QuotaService quota_;
    httplib::Server server_;
    TracedRouter router_;
    ReplicationController controller_;
    IReplicaClient* peer_ = nullptr;
    int port_ = 0;
    std::thread thread_;
};

httplib::Headers auth(const std::string& token = kToken) {
    return {{"Authorization", "Bearer " + token}};
}

}  // namespace

// ---------------------------------------------------------------- JSON

TEST(ReplicationJsonTest, UserSurvivesARoundTrip) {
    User user = makeUser(kAliceId, "alice");
    user.usedBytes = 1234;

    const User back = userFromJson(userToJson(user));

    EXPECT_EQ(back.id, user.id);
    EXPECT_EQ(back.username, user.username);
    EXPECT_EQ(back.email, user.email);
    EXPECT_EQ(back.passwordHash, user.passwordHash);
    EXPECT_EQ(back.quotaBytes, user.quotaBytes);
    EXPECT_EQ(back.usedBytes, 1234U);
}

TEST(ReplicationJsonTest, ReservationSurvivesARoundTripForEveryStatus) {
    for (const auto status : {ReservationStatus::Active, ReservationStatus::Settled, ReservationStatus::Released,
                              ReservationStatus::Expired}) {
        Reservation reservation = makeReservation(kReservationId, kAliceId, 42);
        reservation.status = status;

        const Reservation back = reservationFromJson(reservationToJson(reservation));

        EXPECT_EQ(back.id, reservation.id);
        EXPECT_EQ(back.userId, reservation.userId);
        EXPECT_EQ(back.bytes, 42U);
        EXPECT_EQ(back.status, status);
        EXPECT_EQ(back.createdAt, reservation.createdAt);
        EXPECT_EQ(back.expiresAt, reservation.expiresAt);
    }
}

TEST(ReplicationJsonTest, RejectsAnUnknownReservationStatus) {
    json body = reservationToJson(makeReservation(kReservationId, kAliceId, 1));
    body["status"] = 9;
    EXPECT_THROW(static_cast<void>(reservationFromJson(body)), std::invalid_argument);
    body["status"] = 0;
    EXPECT_THROW(static_cast<void>(reservationFromJson(body)), std::invalid_argument);
}

TEST(ReplicationJsonTest, RejectsAMissingField) {
    json body = userToJson(makeUser(kAliceId, "alice"));
    body.erase("email");
    EXPECT_ANY_THROW(static_cast<void>(userFromJson(body)));
}

TEST(ReplicationJsonTest, SnapshotSurvivesARoundTrip) {
    ReplicaSnapshot snapshot;
    snapshot.users = {makeUser(kAliceId, "alice"), makeUser(kBobId, "bob")};
    snapshot.reservations = {makeReservation(kReservationId, kAliceId, 10)};

    const ReplicaSnapshot back = snapshotFromJson(snapshotToJson(snapshot));

    ASSERT_EQ(back.users.size(), 2U);
    ASSERT_EQ(back.reservations.size(), 1U);
    EXPECT_EQ(back.users[1].username, "bob");
    EXPECT_EQ(back.reservations[0].bytes, 10U);
}

// ---------------------------------------------------------------- supresión

TEST(ReplicationSuppressionTest, IsOnlyActiveWhileTheGuardLives) {
    EXPECT_FALSE(ReplicationSuppression::active());
    {
        const ReplicationSuppression outer;
        EXPECT_TRUE(ReplicationSuppression::active());
        {
            const ReplicationSuppression inner;
            EXPECT_TRUE(ReplicationSuppression::active());
        }
        EXPECT_TRUE(ReplicationSuppression::active());  // el interior no apaga el exterior
    }
    EXPECT_FALSE(ReplicationSuppression::active());
}

TEST(ReplicationSuppressionTest, ItDoesNotLeakToOtherThreads) {
    const ReplicationSuppression guard;
    bool otherThreadSeesIt = true;
    std::thread other([&otherThreadSeesIt] { otherThreadSeesIt = ReplicationSuppression::active(); });
    other.join();
    EXPECT_FALSE(otherThreadSeesIt);
}

// ---------------------------------------------------------------- decoradores

class ReplicatedRepositoryTest : public ::testing::Test {
protected:
    ReplicatedRepositoryTest()
        : usersTemp_("repl_dec_users.dat"),
          reservationsTemp_("repl_dec_res.dat"),
          usersFile_(usersTemp_.path()),
          userIndex_(userPages_),
          fileUsers_(usersFile_, userIndex_),
          users_(fileUsers_, replica_),
          reservationIndex_(reservationPages_),
          fileReservations_(reservationsTemp_.path(), reservationIndex_),
          reservations_(fileReservations_, replica_) {}

    TempFile usersTemp_;
    TempFile reservationsTemp_;
    RecordingReplica replica_;
    UserFile usersFile_;
    MemoryPageStore userPages_;
    BTree userIndex_;
    FileUserRepository fileUsers_;
    ReplicatedUserRepository users_;
    MemoryPageStore reservationPages_;
    BTree reservationIndex_;
    FileReservationRepository fileReservations_;
    ReplicatedReservationRepository reservations_;
};

TEST_F(ReplicatedRepositoryTest, AddingAUserCopiesItToTheOtherNode) {
    EXPECT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);

    ASSERT_EQ(replica_.users.size(), 1U);
    EXPECT_EQ(replica_.users[0].username, "alice");
}

TEST_F(ReplicatedRepositoryTest, ARejectedAddCopiesNothing) {
    ASSERT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);
    replica_.users.clear();

    EXPECT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::IdTaken);

    EXPECT_TRUE(replica_.users.empty());
}

TEST_F(ReplicatedRepositoryTest, UpdateAndModifyCopyTheFinalState) {
    ASSERT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);
    replica_.users.clear();

    User changed = makeUser(kAliceId, "alice");
    changed.email = "nuevo@tec.cr";
    EXPECT_EQ(users_.update(changed), UpdateResult::Updated);
    EXPECT_EQ(users_.modify(kAliceId, [](User& user) { user.usedBytes = 77; }), UpdateResult::Updated);

    ASSERT_EQ(replica_.users.size(), 2U);
    EXPECT_EQ(replica_.users[0].email, "nuevo@tec.cr");
    EXPECT_EQ(replica_.users[1].usedBytes, 77U);
}

TEST_F(ReplicatedRepositoryTest, AFailedUpdateOrModifyCopiesNothing) {
    EXPECT_EQ(users_.update(makeUser(kAliceId, "alice")), UpdateResult::NotFound);
    EXPECT_EQ(users_.modify(kAliceId, [](User&) {}), UpdateResult::NotFound);

    EXPECT_TRUE(replica_.users.empty());
}

TEST_F(ReplicatedRepositoryTest, RemovingAUserTellsTheOtherNode) {
    ASSERT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);

    EXPECT_TRUE(users_.remove(kAliceId));
    EXPECT_FALSE(users_.remove(kAliceId));

    ASSERT_EQ(replica_.removed.size(), 1U);
    EXPECT_EQ(replica_.removed[0], kAliceId);
}

TEST_F(ReplicatedRepositoryTest, ACopyThatFailsDoesNotFailTheWrite) {
    replica_.reachable = false;

    EXPECT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);

    EXPECT_TRUE(users_.findById(kAliceId).has_value());
}

TEST_F(ReplicatedRepositoryTest, NothingIsCopiedWhileSuppressed) {
    {
        const ReplicationSuppression suppression;
        ASSERT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);
        EXPECT_EQ(users_.modify(kAliceId, [](User& user) { user.usedBytes = 5; }), UpdateResult::Updated);
        EXPECT_TRUE(users_.remove(kAliceId));
        EXPECT_TRUE(reservations_.add(makeReservation(kReservationId, kAliceId, 5)));
        reservations_.update(makeReservation(kReservationId, kAliceId, 6));
    }

    EXPECT_TRUE(replica_.users.empty());
    EXPECT_TRUE(replica_.removed.empty());
    EXPECT_TRUE(replica_.reservations.empty());
}

TEST_F(ReplicatedRepositoryTest, ReadsGoStraightToTheLocalData) {
    ASSERT_EQ(users_.add(makeUser(kAliceId, "alice")), AddResult::Added);
    ASSERT_EQ(users_.add(makeUser(kBobId, "bob")), AddResult::Added);

    EXPECT_TRUE(users_.findByUsername("alice").has_value());
    EXPECT_TRUE(users_.findByEmail("bob@tec.cr").has_value());
    EXPECT_EQ(users_.usageTotals().users, 2U);
    std::vector<std::string> names;
    users_.forEachUser([&names](const User& user) { names.push_back(user.username); });
    EXPECT_EQ(names.size(), 2U);
}

TEST_F(ReplicatedRepositoryTest, ReservationsAreCopiedOnAddAndUpdate) {
    EXPECT_TRUE(reservations_.add(makeReservation(kReservationId, kAliceId, 10)));
    EXPECT_FALSE(reservations_.add(makeReservation(kReservationId, kAliceId, 10)));  // repetida: no se copia otra vez
    Reservation settled = makeReservation(kReservationId, kAliceId, 8);
    settled.status = ReservationStatus::Settled;
    reservations_.update(settled);

    ASSERT_EQ(replica_.reservations.size(), 2U);
    EXPECT_EQ(replica_.reservations[1].status, ReservationStatus::Settled);
}

TEST_F(ReplicatedRepositoryTest, ReservationReadsGoStraightToTheLocalData) {
    ASSERT_TRUE(reservations_.add(makeReservation(kReservationId, kAliceId, 10)));

    EXPECT_TRUE(reservations_.find(kReservationId).has_value());
    EXPECT_EQ(reservations_.findActiveExpiredBy(kStart.count()).size(), 0U);
    EXPECT_EQ(reservations_.findActiveExpiredBy(kStart.count() + kReservationLifetime.count()).size(), 1U);
    int count = 0;
    reservations_.forEach([&count](const Reservation&) { ++count; });
    EXPECT_EQ(count, 1);
}

// ---------------------------------------------------------------- aplicar lo que llega

TEST_F(ReplicatedRepositoryTest, ApplyingAReplicatedUserCreatesOrUpdatesItWithoutResending) {
    User incoming = makeUser(kAliceId, "alice");
    incoming.usedBytes = 500;

    applyReplicatedUser(users_, incoming);
    incoming.usedBytes = 900;
    incoming.email = "otro@tec.cr";
    incoming.passwordHash = "$argon2id$otro";
    applyReplicatedUser(users_, incoming);

    const auto stored = users_.findById(kAliceId);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->usedBytes, 900U);
    EXPECT_EQ(stored->email, "otro@tec.cr");
    EXPECT_EQ(stored->passwordHash, "$argon2id$otro");
    EXPECT_TRUE(replica_.users.empty());
}

class CatchUpTest : public ::testing::Test {
protected:
    CatchUpTest()
        : usersTemp_("repl_catchup_users.dat"),
          reservationsTemp_("repl_catchup_res.dat"),
          usersFile_(usersTemp_.path()),
          userIndex_(userPages_),
          fileUsers_(usersFile_, userIndex_),
          reservationIndex_(reservationPages_),
          fileReservations_(reservationsTemp_.path(), reservationIndex_),
          quota_(fileUsers_, fileReservations_, clock_, kReservationLifetime) {}

    TempFile usersTemp_;
    TempFile reservationsTemp_;
    TestClock clock_{kStart};
    UserFile usersFile_;
    MemoryPageStore userPages_;
    BTree userIndex_;
    FileUserRepository fileUsers_;
    MemoryPageStore reservationPages_;
    BTree reservationIndex_;
    FileReservationRepository fileReservations_;
    QuotaService quota_;
    RecordingReplica peer_;
};

TEST_F(CatchUpTest, ReturnsNothingWhenThePeerDoesNotAnswer) {
    EXPECT_FALSE(catchUpFromPeer(peer_, fileUsers_, quota_).has_value());
}

TEST_F(CatchUpTest, AppliesEveryUserAndReservationFromThePeer) {
    ReplicaSnapshot snapshot;
    snapshot.users = {makeUser(kAliceId, "alice"), makeUser(kBobId, "bob")};
    snapshot.reservations = {makeReservation(kReservationId, kAliceId, 10)};
    peer_.snapshot = snapshot;

    const auto report = catchUpFromPeer(peer_, fileUsers_, quota_);

    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->users, 2U);
    EXPECT_EQ(report->reservations, 1U);
    EXPECT_TRUE(fileUsers_.findByUsername("bob").has_value());
    EXPECT_TRUE(fileReservations_.find(kReservationId).has_value());
}

TEST_F(CatchUpTest, ThePeerWinsForRecordsBothNodesHave) {
    User mine = makeUser(kAliceId, "alice");
    mine.usedBytes = 1;
    ASSERT_EQ(fileUsers_.add(mine), AddResult::Added);
    User theirs = mine;
    theirs.usedBytes = 4000;
    peer_.snapshot = ReplicaSnapshot{{theirs}, {}};

    static_cast<void>(catchUpFromPeer(peer_, fileUsers_, quota_));

    EXPECT_EQ(fileUsers_.findById(kAliceId)->usedBytes, 4000U);
}

TEST_F(CatchUpTest, TheQuotaServiceReplacesAnExistingReservation) {
    quota_.applyReplicatedReservation(makeReservation(kReservationId, kAliceId, 10));
    Reservation settled = makeReservation(kReservationId, kAliceId, 7);
    settled.status = ReservationStatus::Settled;

    quota_.applyReplicatedReservation(settled);

    const auto all = quota_.snapshotReservations();
    ASSERT_EQ(all.size(), 1U);
    EXPECT_EQ(all[0].status, ReservationStatus::Settled);
    EXPECT_EQ(all[0].bytes, 7U);
}

// ---------------------------------------------------------------- dos nodos de verdad

class TwoNodesTest : public ::testing::Test {
protected:
    TwoNodesTest() {
        const auto name = std::string{::testing::UnitTest::GetInstance()->current_test_info()->name()};
        a_ = std::make_unique<Node>("a_" + name);
        b_ = std::make_unique<Node>("b_" + name);
        toB_ = std::make_unique<HttpReplicaClient>(kHost, b_->port(), kToken);
        toA_ = std::make_unique<HttpReplicaClient>(kHost, a_->port(), kToken);
        a_->replicateTo(toB_.get());
        b_->replicateTo(toA_.get());
    }

    std::unique_ptr<Node> a_;
    std::unique_ptr<Node> b_;
    std::unique_ptr<HttpReplicaClient> toB_;
    std::unique_ptr<HttpReplicaClient> toA_;
};

TEST_F(TwoNodesTest, AUserCreatedOnOneNodeAppearsOnTheOther) {
    ASSERT_EQ(a_->users().add(makeUser(kAliceId, "alice")), AddResult::Added);

    const auto copy = b_->rawUsers().findById(kAliceId);
    ASSERT_TRUE(copy.has_value());
    EXPECT_EQ(copy->username, "alice");
    EXPECT_EQ(copy->email, "alice@tec.cr");
}

TEST_F(TwoNodesTest, ChangesAndDeletionsFollowTheUser) {
    ASSERT_EQ(a_->users().add(makeUser(kAliceId, "alice")), AddResult::Added);

    ASSERT_EQ(a_->users().modify(kAliceId, [](User& user) { user.usedBytes = 321; }), UpdateResult::Updated);
    EXPECT_EQ(b_->rawUsers().findById(kAliceId)->usedBytes, 321U);

    ASSERT_TRUE(a_->users().remove(kAliceId));
    EXPECT_FALSE(b_->rawUsers().findById(kAliceId).has_value());
}

TEST_F(TwoNodesTest, AReservationAndTheUsedSpaceAreCopied) {
    ASSERT_EQ(a_->users().add(makeUser(kAliceId, "alice")), AddResult::Added);

    const auto outcome = a_->quota().reserve({kReservationId, kAliceId, 1000, std::nullopt});

    ASSERT_EQ(outcome.status, ReserveStatus::Created);
    EXPECT_EQ(b_->rawUsers().findById(kAliceId)->usedBytes, 1000U);
    const auto copy = b_->reservations().find(kReservationId);
    ASSERT_TRUE(copy.has_value());
    EXPECT_EQ(copy->bytes, 1000U);
    EXPECT_EQ(copy->status, ReservationStatus::Active);
}

TEST_F(TwoNodesTest, WritesOnEitherNodeConvergeWithoutLooping) {
    ASSERT_EQ(a_->users().add(makeUser(kAliceId, "alice")), AddResult::Added);
    ASSERT_EQ(b_->users().add(makeUser(kBobId, "bob")), AddResult::Added);

    EXPECT_TRUE(a_->rawUsers().findById(kBobId).has_value());
    EXPECT_TRUE(b_->rawUsers().findById(kAliceId).has_value());
    EXPECT_EQ(a_->rawUsers().usageTotals().users, 2U);
    EXPECT_EQ(b_->rawUsers().usageTotals().users, 2U);
}

TEST_F(TwoNodesTest, ANodeKeepsWorkingWhenTheOtherIsDown) {
    b_->stop();

    EXPECT_EQ(a_->users().add(makeUser(kAliceId, "alice")), AddResult::Added);
    EXPECT_EQ(a_->users().add(makeUser(kBobId, "bob")), AddResult::Added);  // ya con la pausa: no espera otra vez

    EXPECT_EQ(a_->rawUsers().usageTotals().users, 2U);
}

TEST_F(TwoNodesTest, ANodeThatCameBackCatchesUpFromTheOther) {
    a_->replicateTo(nullptr);  // A trabaja mientras B "estaba caído"
    ASSERT_EQ(a_->users().add(makeUser(kAliceId, "alice")), AddResult::Added);
    ASSERT_EQ(a_->users().add(makeUser(kBobId, "bob")), AddResult::Added);
    ASSERT_TRUE(a_->quota().reserve({kReservationId, kAliceId, 50, std::nullopt}).status == ReserveStatus::Created);
    ASSERT_FALSE(b_->rawUsers().findById(kAliceId).has_value());

    const auto report = catchUpFromPeer(*toA_, b_->users(), b_->quota());

    ASSERT_TRUE(report.has_value());
    EXPECT_EQ(report->users, 2U);
    EXPECT_EQ(report->reservations, 1U);
    EXPECT_EQ(b_->rawUsers().findById(kAliceId)->usedBytes, 50U);
    EXPECT_TRUE(b_->reservations().find(kReservationId).has_value());
}

// ---------------------------------------------------------------- cliente HTTP

TEST(HttpReplicaClientTest, StopsTryingForAWhileAfterAFailure) {
    HttpReplicaClient client(kHost, 1, kToken, std::chrono::milliseconds{200}, std::chrono::milliseconds{60'000});

    EXPECT_FALSE(client.pushUser(makeUser(kAliceId, "alice")));
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(client.pushUser(makeUser(kAliceId, "alice")));
    EXPECT_FALSE(client.pushUserRemoved(kAliceId));
    EXPECT_FALSE(client.pushReservation(makeReservation(kReservationId, kAliceId, 1)));
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::milliseconds{100});  // sin conectar: instantáneo
}

TEST(HttpReplicaClientTest, AWrongServiceTokenCountsAsAFailure) {
    Node peer("recover");
    HttpReplicaClient wrong(kHost, peer.port(), "token-incorrecto-pero-con-mas-de-32-caracteres",
                            std::chrono::milliseconds{500}, std::chrono::milliseconds{0});

    EXPECT_FALSE(wrong.pushUser(makeUser(kAliceId, "alice")));  // 401: se considera fallo
    EXPECT_FALSE(wrong.fetchSnapshot().has_value());
}

TEST(HttpReplicaClientTest, SnapshotOfAnUnreachablePeerIsNothing) {
    HttpReplicaClient client(kHost, 1, kToken);
    EXPECT_FALSE(client.fetchSnapshot().has_value());
}

// ---------------------------------------------------------------- endpoints internos

class ReplicationControllerTest : public ::testing::Test {
protected:
    ReplicationControllerTest() : node_("controller") {}

    httplib::Result put(const std::string& path, const json& body, const httplib::Headers& headers = auth()) {
        httplib::Client client(kHost, node_.port());
        return client.Put(std::string{kBase} + path, headers, body.dump(), "application/json");
    }

    Node node_;
};

TEST_F(ReplicationControllerTest, RejectsRequestsWithoutAValidServiceToken) {
    httplib::Client client(kHost, node_.port());

    EXPECT_EQ(client.Get(std::string{kBase} + "/snapshot")->status, 401);
    EXPECT_EQ(client.Get(std::string{kBase} + "/snapshot", auth("token-equivocado-de-mas-de-32-caracteres!!"))->status, 401);
    EXPECT_EQ(client.Delete(std::string{kBase} + "/users/" + kAliceId)->status, 401);
    EXPECT_EQ(put("/users/" + kAliceId, userToJson(makeUser(kAliceId, "alice")), {})->status, 401);
}

TEST_F(ReplicationControllerTest, StoresAUserSentByThePeer) {
    const auto result = put("/users/" + kAliceId, userToJson(makeUser(kAliceId, "alice")));

    ASSERT_TRUE(result);
    EXPECT_EQ(result->status, 204);
    EXPECT_TRUE(node_.rawUsers().findById(kAliceId).has_value());
}

TEST_F(ReplicationControllerTest, RejectsABodyThatDoesNotMatchTheRoute) {
    EXPECT_EQ(put("/users/" + kBobId, userToJson(makeUser(kAliceId, "alice")))->status, 400);
    EXPECT_EQ(put("/users/" + kAliceId, json{{"id", kAliceId}})->status, 400);
    EXPECT_EQ(put("/reservations/" + kAliceId, reservationToJson(makeReservation(kReservationId, kAliceId, 1)))->status, 400);
    json badStatus = reservationToJson(makeReservation(kReservationId, kAliceId, 1));
    badStatus["status"] = 77;
    EXPECT_EQ(put("/reservations/" + kReservationId, badStatus)->status, 400);
}

TEST_F(ReplicationControllerTest, RejectsABodyThatIsNotJson) {
    httplib::Client client(kHost, node_.port());
    const auto result = client.Put(std::string{kBase} + "/users/" + kAliceId, auth(), "esto no es json", "application/json");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->status, 400);
}

TEST_F(ReplicationControllerTest, StoresAReservationAndDeletesAUser) {
    ASSERT_EQ(put("/users/" + kAliceId, userToJson(makeUser(kAliceId, "alice")))->status, 204);
    ASSERT_EQ(put("/reservations/" + kReservationId, reservationToJson(makeReservation(kReservationId, kAliceId, 5)))->status, 204);
    EXPECT_TRUE(node_.reservations().find(kReservationId).has_value());

    httplib::Client client(kHost, node_.port());
    const auto deleted = client.Delete(std::string{kBase} + "/users/" + kAliceId, auth());

    ASSERT_TRUE(deleted);
    EXPECT_EQ(deleted->status, 204);
    EXPECT_FALSE(node_.rawUsers().findById(kAliceId).has_value());
}

TEST_F(ReplicationControllerTest, TheSnapshotHoldsEveryUserAndReservation) {
    ASSERT_EQ(node_.rawUsers().add(makeUser(kAliceId, "alice")), AddResult::Added);
    ASSERT_EQ(node_.rawUsers().add(makeUser(kBobId, "bob")), AddResult::Added);
    ASSERT_TRUE(node_.quota().reserve({kReservationId, kAliceId, 5, std::nullopt}).status == ReserveStatus::Created);

    httplib::Client client(kHost, node_.port());
    const auto result = client.Get(std::string{kBase} + "/snapshot", auth());

    ASSERT_TRUE(result);
    ASSERT_EQ(result->status, 200);
    const ReplicaSnapshot snapshot = snapshotFromJson(json::parse(result->body));
    EXPECT_EQ(snapshot.users.size(), 2U);
    ASSERT_EQ(snapshot.reservations.size(), 1U);
    EXPECT_EQ(snapshot.reservations[0].bytes, 5U);
}

// ---------------------------------------------------------------- configuración y cliente nulo

TEST(ReplicationConfigTest, ReplicationIsOffWithoutAPeer) {
    const auto config = Config::fromEnvironment(testing::FakeEnvironment{
        {{"JWT_SECRET", "un-secreto-de-prueba-con-mas-de-32-bytes!"}, {"SERVICE_TOKEN", kToken}}});

    EXPECT_TRUE(config.peerHost.empty());
    EXPECT_EQ(config.peerPort, 0);
}

TEST(ReplicationConfigTest, ReadsThePeerFromTheEnvironment) {
    const auto config = Config::fromEnvironment(testing::FakeEnvironment{{{"JWT_SECRET", "un-secreto-de-prueba-con-mas-de-32-bytes!"},
                                                                          {"SERVICE_TOKEN", kToken},
                                                                          {"USERS_PEER_HOST", "nodo-b"},
                                                                          {"USERS_PEER_PORT", "19081"}}});

    EXPECT_EQ(config.peerHost, "nodo-b");
    EXPECT_EQ(config.peerPort, 19081);
}

TEST(ReplicationConfigTest, ThePeerPortDefaultsToTheServicePortAndMustBeValid) {
    const std::map<std::string, std::string, std::less<>> base{
        {"JWT_SECRET", "un-secreto-de-prueba-con-mas-de-32-bytes!"}, {"SERVICE_TOKEN", kToken}, {"USERS_PEER_HOST", "nodo-b"}};
    EXPECT_EQ(Config::fromEnvironment(testing::FakeEnvironment{base}).peerPort, 8080);

    auto invalid = base;
    invalid["USERS_PEER_PORT"] = "0";
    EXPECT_THROW(static_cast<void>(Config::fromEnvironment(testing::FakeEnvironment{invalid})), std::invalid_argument);
}

TEST(NullReplicaClientTest, CopiesNothingAndHasNoSnapshot) {
    NullReplicaClient replica;

    EXPECT_TRUE(replica.pushUser(makeUser(kAliceId, "alice")));
    EXPECT_TRUE(replica.pushUserRemoved(kAliceId));
    EXPECT_TRUE(replica.pushReservation(makeReservation(kReservationId, kAliceId, 1)));
    EXPECT_FALSE(replica.fetchSnapshot().has_value());
}

}  // namespace tecflix::users
