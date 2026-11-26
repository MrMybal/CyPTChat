#include <CyPTChat/CyPTChat.hpp>
#include <CyTransport/Loopback/LoopbackBackend.hpp>
#ifdef CYPTCHAT_TEST_ATTACHMENTS
#include <CyPTChat/Adapters/CyPSendProvider.hpp>
#include <CyPSend/Blake3/Blake3Hasher.hpp>
#include <CyPSend/TransferManager.hpp>
#include "Adapters/FramedChannel.hpp"
#include "CrashProcess.hpp"
namespace cyptchat::test {
void mutateAttachmentJournal(const std::filesystem::path&, const std::string&);
}
#endif
#ifdef CYPTCHAT_TEST_RTC
#include <CyPTChat/Adapters/CyRtcProvider.hpp>
#endif
#include <algorithm>
#include <atomic>
#include <fstream>
#include <future>
#include <iostream>
#include <set>
#include <source_location>
#include <thread>

using namespace cyptchat;
namespace {
int assertions = 0;
#define CHECK(...)                                                                                           \
    do {                                                                                                     \
        ++assertions;                                                                                        \
        if (!(__VA_ARGS__))                                                                                  \
            throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) +                \
                                     " " #__VA_ARGS__);                                                      \
    } while (false)
template <class F> void throws(F function) {
    bool caught = false;
    try {
        function();
    } catch (const std::exception&) {
        caught = true;
    }
    CHECK(caught);
}
Identity identity(unsigned char value) {
    std::array<std::uint8_t, 32> seed{};
    seed.fill(value);
    return Identity(seed);
}
struct Temp {
    std::filesystem::path path;
    Temp() {
        std::array<std::uint8_t, 8> random{};
        secureRandom(random);
        path = std::filesystem::current_path() / ("cyptchat-test-" + hex(random));
        std::filesystem::create_directories(path);
    }
    ~Temp() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};
EngineOptions options(const PublicKey& root, std::filesystem::path db = ":memory:") {
    EngineOptions o;
    o.guildRoots["guild"] = root;
    o.database = std::move(db);
    return o;
}
Event commit(Engine& engine, EventPayload payload) {
    auto e = engine.create("guild", std::move(payload));
    auto result = engine.ingest(e);
    CHECK(result.status == EventStatus::Accepted);
    return *engine.event(e.id);
}
void replicate(const Engine& from, Engine& to, bool reverse = false) {
    auto events = from.events(true);
    if (reverse)
        std::reverse(events.begin(), events.end());
    for (const auto& e : events)
        (void)to.ingest(e);
}
struct Fixture {
    PublicKey root = identity(1).publicKey();
    Engine a{identity(1), options(root)};
    std::unique_ptr<Engine> b;
    explicit Fixture(bool routed = true) {
        auto o = options(root);
        if (routed)
            o.authorize = [this](const Event& e) -> std::optional<AuthorityReceipt> {
                return a.authorize(e);
            };
        b = std::make_unique<Engine>(identity(2), o);
        (void)commit(a, GuildUpsert{"CyLink"});
        (void)commit(a, ChannelUpsert{{"general", "guild", "general"}});
        (void)commit(a, ChannelUpsert{{"voice", "guild", "voice", ChannelKind::Voice}});
        (void)commit(a, RoleUpsert{{"writer",
                                    "guild",
                                    "Writer",
                                    {},
                                    permissions::VIEW_CHANNEL | permissions::SEND_MESSAGES |
                                        permissions::ATTACH_FILES | permissions::CONNECT_VOICE |
                                        permissions::SCREEN_SHARE}});
        (void)commit(a, MemberRoleAssign{b->peerId(), "writer", true});
        replicate(a, *b);
    }
};
template <class Predicate, class Step>
void until(Predicate predicate, Step step, std::chrono::milliseconds timeout = std::chrono::seconds(8)) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!predicate() && std::chrono::steady_clock::now() < end) {
        step();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(predicate());
}
struct Network {
    std::shared_ptr<cytransport::loopback::LoopbackHub> hub = cytransport::loopback::createLoopbackHub();
    std::shared_ptr<cytransport::ITransportBackend> a, b;
    std::shared_ptr<cytransport::IPeerSession> ab, ba;
    Network(Engine& left, Engine& right)
        : a(cytransport::loopback::createLoopbackBackend(hub, cytransport::PeerId(left.publicKey()), {256})),
          b(cytransport::loopback::createLoopbackBackend(hub, cytransport::PeerId(right.publicKey()),
                                                         {256})) {}
    void connect() {
        CHECK(b->listen());
        auto promise = std::make_shared<std::promise<std::shared_ptr<cytransport::IPeerSession>>>();
        auto future = promise->get_future();
        CHECK(a->connect({.peer = b->localPeerId()}, [promise](auto result) {
            if (result)
                promise->set_value(result.value());
            else
                promise->set_exception(
                    std::make_exception_ptr(std::runtime_error("Loopback connect failed")));
        }));
        CHECK(future.wait_for(std::chrono::seconds(3)) == std::future_status::ready);
        ab = future.get();
        ba = b->findSession(a->localPeerId());
        CHECK(ba);
    }
    ~Network() {
        a->shutdown();
        b->shutdown();
    }
};
void cryptoClock() {
    auto seed = unhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    std::array<std::uint8_t, 32> value{};
    std::copy(seed.begin(), seed.end(), value.begin());
    Identity signer(value);
    CHECK(signer.peerId() == "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    CHECK(hex(signer.sign({})) == "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590"
                                  "a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    auto recipient = identity(2);
    Bytes data{1, 2, 3};
    auto sealed = Identity::sealTo(recipient.publicKey(), data, "bound");
    CHECK(recipient.openSealed(sealed, "bound") == data);
    throws([&] { (void)signer.openSealed(sealed, "bound"); });
    throws([&] { (void)recipient.openSealed(sealed, "other"); });
    std::int64_t now = 1000;
    HybridLogicalClock clock([&] { return now; });
    auto first = clock.tick();
    now = 900;
    CHECK(clock.tick() > first);
    CHECK(clock.observe({1100, 9}) == Hlc{1100, 10});
    clock.restore({1100, UINT32_MAX});
    CHECK(clock.tick() == Hlc{1101, 0});
    throws([] { (void)Hlc::parse("10:1bad"); });
}
void authoritySecurity() {
    Fixture f(false);
    auto proposal = f.b->sendMessage("guild", "general", "offline proposal");
    CHECK(!proposal.authority);
    CHECK(f.b->history("general", Hlc::maximum(), 10).empty());
    auto receipt = f.a.authorize(proposal);
    CHECK(receipt.approved);
    auto certified = *f.a.event(proposal.id);
    CHECK(f.b->ingest(certified).status == EventStatus::Accepted);
    CHECK(f.b->history("general", Hlc::maximum(), 10).size() == 1);
    auto changed = f.b->editMessage("guild", "general", proposal.id, "edited");
    CHECK(!changed.authority);
    (void)f.a.authorize(changed);
    CHECK(f.b->ingest(*f.a.event(changed.id)).status == EventStatus::Accepted);
    CHECK(f.b->history("general", Hlc::maximum(), 1).front().markdown == "edited");
    (void)commit(f.a, MemberRoleAssign{f.b->peerId(), "writer", false});
    auto attack = f.b->create(
        "guild", MsgCreate{"general", encodeMessageBody("backdated attack", {}), false, 0, false});
    attack.time = {1, 0};
    auto signer = identity(2);
    signEvent(attack, signer);
    auto denied = f.a.authorize(attack);
    CHECK(!denied.approved);
    auto rejection = *f.a.event(attack.id);
    CHECK(f.b->ingest(rejection).status == EventStatus::Rejected);
    auto forged = rejection;
    forged.authority->approved = true;
    CHECK(f.b->ingest(forged).status == EventStatus::Rejected);
    CHECK(f.a.history("general", Hlc::maximum(), 100).size() == 1);
    auto modified = certified;
    std::get<MsgCreate>(modified.payload).body.back() ^= 1;
    CHECK(f.a.ingest(modified).status == EventStatus::Rejected);
    auto fork = certified;
    fork.authority.reset();
    std::get<MsgCreate>(fork.payload).body = encodeMessageBody("sequence fork", {});
    signEvent(fork, signer);
    CHECK(!f.a.authorize(fork).approved);
    CHECK(f.a.history("general", Hlc::maximum(), 100).size() == 1);
    CHECK(verifyAuthority(certified, f.root));
    CHECK(decodeEvent(encodeEvent(certified)).authority == certified.authority);
    // Reordered certified history is accepted using the signed control chain, without trusting HLC.
    Engine reader(identity(1), options(f.root));
    replicate(f.a, reader, true);
    CHECK(reader.history("general", Hlc::maximum(), 100).size() == 1);
    CHECK(reader.history("general", Hlc::maximum(), 1).front().markdown == "edited");
    auto deletion = commit(f.a, MsgDelete{proposal.id, "general"});
    Engine delayed(identity(1), options(f.root));
    for (const auto& e : f.a.events())
        if (e.isControl())
            (void)delayed.ingest(e);
    (void)delayed.ingest(certified);
    (void)delayed.ingest(deletion);
    (void)delayed.ingest(*f.a.event(changed.id));
    CHECK(delayed.message(proposal.id)->deleted);
    const auto delayedEvents = delayed.events();
    CHECK(std::any_of(delayedEvents.begin(), delayedEvents.end(),
                      [&](const auto& e) { return e.id == changed.id; }));
}
void delegatedRevocation() {
    Fixture f;
    Engine child(identity(3), options(f.root));
    (void)commit(f.a, RoleUpsert{{"delegator",
                                  "guild",
                                  "Delegator",
                                  {},
                                  permissions::VIEW_CHANNEL | permissions::SEND_MESSAGES |
                                      permissions::MANAGE_ROLES}});
    (void)commit(f.a, MemberRoleAssign{f.b->peerId(), "delegator", true});
    replicate(f.a, *f.b);
    (void)commit(
        *f.b,
        RoleUpsert{
            {"child-role", "guild", "Child", {}, permissions::VIEW_CHANNEL | permissions::SEND_MESSAGES}});
    (void)commit(*f.b, MemberRoleAssign{child.peerId(), "child-role", true});
    replicate(f.a, child);
    CHECK(child.permissionsAt(child.peerId(), "guild", "general") & permissions::SEND_MESSAGES);
    auto approved = child.sendMessage("guild", "general", "delegated");
    CHECK(f.a.authorize(approved).approved);
    (void)commit(f.a, MemberRoleAssign{f.b->peerId(), "delegator", false});
    auto attack = child.create(
        "guild", MsgCreate{"general", encodeMessageBody("backdated delegated", {}), false, 0, false});
    attack.time = {1, 0};
    auto signer = identity(3);
    signEvent(attack, signer);
    CHECK(!f.a.authorize(attack).approved);
    CHECK(!(f.a.permissionsAt(child.peerId(), "guild", "general") & permissions::SEND_MESSAGES));
}
void privateRotation() {
    Fixture f;
    Engine c(identity(3), options(f.root));
    (void)commit(f.a, MemberRoleAssign{c.peerId(), "writer", true});
    (void)commit(f.a, ChannelUpsert{{"private", "guild", "private", ChannelKind::Text, true, 1}});
    auto oldKey = f.a.generateChannelKey("private", 1);
    (void)f.a.shareChannelKey("guild", "private", 1, f.b->publicKey());
    (void)f.a.shareChannelKey("guild", "private", 1, c.publicKey());
    AttachmentRef ref{"private-file", std::string(64, 'a'), "image.png", "image/png", 12, {}};
    auto initial = f.a.sendMessage("guild", "private", "secret", {ref});
    replicate(f.a, *f.b, true);
    replicate(f.a, c, true);
    CHECK(f.b->history("private", Hlc::maximum(), 1).front().markdown == "secret");
    CHECK(c.attachment(ref.id));
    (void)commit(f.a, MemberRoleAssign{f.b->peerId(), "writer", false});
    CHECK(f.a.channel("private")->keyEpoch == 2);
    auto next = f.a.sendMessage("guild", "private", "rotated");
    throws([&] { (void)decrypt(oldKey, std::get<MsgCreate>(next.payload).body); });
    replicate(f.a, c);
    CHECK(c.history("private", Hlc::maximum(), 1).front().markdown == "rotated");
    replicate(f.a, *f.b);
    CHECK(f.b->history("private", Hlc::maximum(), 10).empty());
    CHECK(!f.b->attachment(ref.id));
    CHECK(!f.b->channel("private"));
    secureWipe(oldKey);
    CHECK(initial.authority);
}
void pagesRpcAndIndex() {
    Fixture f;
    const Hlc same{100, 0};
    auto root = identity(1);
    std::set<std::string> expected;
    for (int i = 0; i < 7; ++i) {
        auto event = f.a.create(
            "guild", MsgCreate{"general", encodeMessageBody(std::to_string(i), {}), false, 0, false});
        event.time = same;
        signEvent(event, root);
        CHECK(f.a.ingest(event).status == EventStatus::Accepted);
        expected.insert(event.id);
    }
    std::set<std::string> actual;
    HistoryCursor cursor;
    do {
        auto page = f.a.historyPage("general", cursor, 2);
        for (const auto& m : page.messages)
            CHECK(actual.insert(m.id).second);
        if (!page.next)
            break;
        cursor = *page.next;
    } while (true);
    CHECK(actual == expected);
    FrontendBridge bridge(f.a);
    auto response = bridge.dispatch(
        R"([{"jsonrpc":"2.0","id":1,"method":"channels.list","params":{"guildId":"guild"}},{"jsonrpc":"2.0","method":"channels.list","params":{"guildId":"guild"}},{"jsonrpc":"2.0","id":2,"method":"missing"}])");
    CHECK(response.front() == '[' && response.find("-32601") != std::string::npos);
    CHECK(bridge.dispatch("{").find("-32700") != std::string::npos);
    AttachmentRef ref{"first-file", std::string(64, 'b'), "first.bin", "application/octet-stream", 1, {}};
    (void)f.a.sendMessage("guild", "general", "attachment", {ref});
    for (int i = 0; i < 1002; ++i)
        (void)f.a.sendMessage("guild", "general", "backfill");
    CHECK(f.a.attachment(ref.id));
    struct Provider final : IAttachmentTransferProvider {
        bool called{};
        void download(const AttachmentRef&, std::function<void(TransferResult)> done) override {
            called = true;
            done({true, "file", {}});
        }
        void cancel(const std::string&) override {}
    };
    auto provider = std::make_shared<Provider>();
    bridge.setAttachmentProvider(provider);
    bridge.downloadAttachment(ref.id);
    CHECK(provider->called);
    const auto ast = parseMarkdown("Hi @alice #general `@literal`\n> quote\n```cpp\ncode\n```\n");
    CHECK(ast.children.size() == 3);
    CHECK(ast.children.back().kind == MarkdownKind::CodeBlock);
    const auto rich =
        parseMarkdown("# Heading\n\n- [x] **strong** and *emphasis*\n\n| a | b |\n|---|---|\n| one | ~~two~~ "
                      "|\n\n[unsafe](javascript:alert) [safe](https://example.test) &amp; &#x41;\n");
    std::set<MarkdownKind> kinds;
    bool unsafe = false, safe = false;
    auto visit = [&](auto&& self, const MarkdownNode& node) -> void {
        kinds.insert(node.kind);
        if (node.kind == MarkdownKind::Link) {
            if (node.info.empty())
                unsafe = true;
            if (node.info == "https://example.test")
                safe = true;
        }
        for (const auto& child : node.children)
            self(self, child);
    };
    visit(visit, rich);
    CHECK(kinds.contains(MarkdownKind::Heading));
    CHECK(kinds.contains(MarkdownKind::Table));
    CHECK(kinds.contains(MarkdownKind::Strong));
    CHECK(kinds.contains(MarkdownKind::Strikethrough));
    CHECK(unsafe && safe);
    CHECK(parseMarkdown("").children.empty());
    SyncScheduler scheduler;
    for (int i = 0; i < 20; ++i)
        CHECK(scheduler.enqueue({SyncPriority::Realtime, {"r", {}, 1}}));
    CHECK(scheduler.enqueue({SyncPriority::BackgroundBackfill, {"b", {}, 1}}));
    bool background = false;
    for (int i = 0; i < 13; ++i) {
        auto work = scheduler.take();
        if (work && work->priority == SyncPriority::BackgroundBackfill)
            background = true;
    }
    CHECK(background);
}
void segmentsAndPersistence() {
    Temp temp;
    Fixture f(false);
    FileSegmentSync a(f.a, {temp.path / "a"}), b(*f.b, {temp.path / "b"});
    throws([&] { FileSegmentSync duplicate(f.a, {temp.path / "a"}); });
    auto copy = [&](const std::string& from, const std::string& to) {
        for (const auto& file : std::filesystem::directory_iterator(temp.path / from))
            if (file.path().extension() == ".cypseg")
                std::filesystem::copy_file(file.path(), temp.path / to / file.path().filename(),
                                           std::filesystem::copy_options::overwrite_existing);
    };
    (void)a.exportLocal();
    copy("a", "b");
    CHECK(b.importSegments().errors.empty());
    auto pending = f.b->sendMessage("guild", "general", "folder proposal");
    CHECK(!pending.authority);
    CHECK(b.exportLocal().accepted > 0);
    copy("b", "a");
    (void)a.importSegments();
    CHECK(f.a.event(pending.id)->authority->approved);
    (void)a.exportLocal();
    copy("a", "b");
    (void)b.importSegments();
    CHECK(f.b->history("general", Hlc::maximum(), 1).front().markdown == "folder proposal");
    CHECK(b.importSegments().accepted == 0);
    std::filesystem::path segment;
    for (const auto& entry : std::filesystem::directory_iterator(temp.path / "a"))
        if (entry.path().extension() == ".cypseg" &&
            entry.path().filename().string().starts_with("author_" + f.a.peerId()))
            segment = entry.path();
    CHECK(!segment.empty());
    const auto complete = std::filesystem::file_size(segment);
    {
        std::ofstream out(segment, std::ios::binary | std::ios::app);
        out.put('\x20');
    }
    CHECK(a.importSegments().errors.empty());
    (void)a.exportLocal();
    CHECK(std::filesystem::file_size(segment) == complete);
    const auto damaged = temp.path / "b" / segment.filename();
    std::filesystem::copy_file(segment, damaged, std::filesystem::copy_options::overwrite_existing);
    {
        std::fstream out(damaged, std::ios::binary | std::ios::in | std::ios::out);
        out.seekp(80);
        out.put('\xff');
    }
    CHECK(!b.importSegments().errors.empty());
    Temp database;
    std::uint64_t previous{}, reserved{};
    {
        Engine owner(identity(1), options(f.root, database.path / "persistent.db"));
        replicate(f.a, owner);
        previous = owner.sendMessage("guild", "general", "before restart").authority->order;
        reserved =
            owner.create("guild", MsgCreate{"general", encodeMessageBody("uncommitted", {}), false, 0, false})
                .sequence;
    }
    {
        Engine owner(identity(1), options(f.root, database.path / "persistent.db"));
        const auto next = owner.sendMessage("guild", "general", "after restart");
        CHECK(next.authority->order > previous);
        CHECK(next.sequence > reserved);
        CHECK(owner.history("general", Hlc::maximum(), 100).size() == 3);
    }
}
void networkAuthority() {
    Fixture f(false);
    for (int i = 0; i < 8; ++i)
        (void)f.a.sendMessage("guild", "general", "old");
    Network network(f.a, *f.b);
    TransportSync a(f.a, {BackfillPolicy::None, 7, 16 * 1024 * 1024, std::chrono::milliseconds(50)}),
        b(*f.b, {BackfillPolicy::None, 7, 16 * 1024 * 1024, std::chrono::milliseconds(50)});
    a.attach(network.a);
    b.attach(network.b);
    network.connect();
    a.connect(network.ab);
    auto pump = [&] {
        for (const auto& error : a.pump())
            throw std::runtime_error(error);
        for (const auto& error : b.pump())
            throw std::runtime_error(error);
    };
    auto pending = f.b->sendMessage("guild", "general", "live proposal");
    CHECK(!pending.authority);
    until([&] { return f.b->event(pending.id)->authority.has_value(); }, pump);
    CHECK(f.b->event(pending.id)->authority->approved);
    CHECK(f.b->history("general", Hlc::maximum(), 100).size() == 1);
    b.requestHistoryWindow("general", pending.time, 3);
    until([&] { return f.b->history("general", Hlc::maximum(), 100).size() == 4; }, pump);
    std::atomic<bool> typing{}, expired{};
    a.setEphemeralHandler([&](const auto&, const auto& state) {
        if (state.expired)
            expired = true;
        else
            typing = true;
    });
    b.sendEphemeral(
        {EphemeralKind::Typing, "guild", "general", "yes", HybridLogicalClock::wallTimeMs() + 150});
    until([&] { return expired.load(); }, pump);
    CHECK(typing);
    // Exceed scheduler capacity without pumping: live reconciliation must recover every tail event
    // even when historical backfill is explicitly disabled.
    Event tail;
    for (int i = 0; i < 1050; ++i)
        tail = f.a.sendMessage("guild", "general", "burst");
    until(
        [&] {
            const auto event = f.b->event(tail.id);
            return event && event->authority && event->authority->approved;
        },
        pump, std::chrono::seconds(60));
    CHECK(f.b->message(tail.id)->markdown == "burst");
    // Keep Bob unaware of the revocation while the owner refuses a backdated proposal.
    auto revoke = commit(f.a, MemberRoleAssign{f.b->peerId(), "writer", false});
    (void)revoke;
    auto attack =
        f.b->create("guild", MsgCreate{"general", encodeMessageBody("network attack", {}), false, 0, false});
    attack.time = {1, 0};
    auto signer = identity(2);
    signEvent(attack, signer);
    CHECK(f.b->ingest(attack).status == EventStatus::Pending);
    until([&] { return f.b->event(attack.id)->authority.has_value(); }, pump);
    CHECK(!f.b->event(attack.id)->authority->approved);
    until([&] { return !f.b->channel("general").has_value(); }, pump);
    CHECK(f.a.history("general", Hlc::maximum(), 100).size() == 100);
}
#ifdef CYPTCHAT_TEST_ATTACHMENTS
std::filesystem::path testExecutable;
struct AttachmentMesh {
    Temp temp;
    Fixture f;
    Engine c{identity(3), options(f.root)};
    Network origin{f.a, *f.b}, mirror{c, *f.b};
    std::unique_ptr<CyPSendProvider> a, b, replica;
    unsigned fileNumber{};
    explicit AttachmentMesh(std::uint64_t originBandwidth = 0, std::uint64_t mirrorBandwidth = 0,
                            std::size_t maximumAttempts = 8, bool resume = true,
                            std::function<void(const AttachmentTransferProgress&)> progress = {},
                            bool persistentClient = false, bool retain = true) {
        if (persistentClient) {
            f.b = std::make_unique<Engine>(identity(2), options(f.root, temp.path / "engine.db"));
            replicate(f.a, *f.b);
        }
        (void)commit(f.a, MemberRoleAssign{c.peerId(), "writer", true});
        replicate(f.a, *f.b);
        replicate(f.a, c);
        auto settings = [&](const char* name, std::uint64_t bandwidth) {
            CyPSendProviderOptions value{temp.path / name};
            // Leave CPU scheduling headroom when toolchain/package builds run concurrently.
            value.discoveryTimeout = std::chrono::milliseconds(500);
            value.requestTimeout = std::chrono::milliseconds(2000);
            value.bandwidthBytesPerSecond = bandwidth;
            value.maximumSourceAttempts = maximumAttempts;
            value.resumeOnSourceChange = resume;
            value.resumeAfterRestart = retain;
            value.automaticResume =
                false; // Manual API scenarios opt out; automatic scenarios reopen with defaults.
            if (std::string_view(name) == "client")
                value.onProgress = progress;
            return value;
        };
        a = std::make_unique<CyPSendProvider>(f.a, settings("origin", originBandwidth));
        b = std::make_unique<CyPSendProvider>(*f.b, settings("client", 0));
        replica = std::make_unique<CyPSendProvider>(c, settings("mirror", mirrorBandwidth));
        a->attach(origin.a);
        b->attach(origin.b);
        replica->attach(mirror.a);
        b->attach(mirror.b);
        origin.connect();
        mirror.connect();
        a->addPeer(origin.ab);
        b->addPeer(origin.ba);
        replica->addPeer(mirror.ab);
        b->addPeer(mirror.ba);
    }
    AttachmentRef publish(bool mirrored = true, std::size_t size = 200000) {
        Bytes content(size);
        ++fileNumber;
        for (std::size_t i = 0; i < content.size(); ++i)
            content[i] = static_cast<std::uint8_t>((i + fileNumber) % 251);
        const auto path = temp.path / ("source" + std::to_string(fileNumber));
        {
            std::ofstream output(path, std::ios::binary);
            output.write(reinterpret_cast<const char*>(content.data()),
                         static_cast<std::streamsize>(content.size()));
        }
        const auto ref = a->publishFile("guild", "general", path, "application/octet-stream");
        if (mirrored)
            CHECK(replica->publishFile("guild", "general", path, ref.mime).blake3Hash == ref.blake3Hash);
        (void)f.a.sendMessage("guild", "general", "discoverable", {ref});
        replicate(f.a, *f.b);
        replicate(f.a, c);
        return ref;
    }
    void pump(bool originEnabled = true, bool mirrorEnabled = true) {
        const auto checkErrors = [](auto errors) {
            if (!errors.empty())
                throw std::runtime_error(errors.front());
        };
        if (originEnabled)
            checkErrors(a->pump());
        if (mirrorEnabled)
            checkErrors(replica->pump());
        checkErrors(b->pump());
    }
    bool receiving() const {
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(temp.path / "client" / "incoming"))
            if (entry.is_regular_file())
                return true;
        return false;
    }
    static void verify(const TransferResult& result, const AttachmentRef& ref,
                       std::source_location where = std::source_location::current()) {
        if (!result.success)
            throw std::runtime_error("Attachment at line " + std::to_string(where.line()) + ": " +
                                     result.error);
        CHECK(result.success);
        std::ifstream input(result.path, std::ios::binary);
        Bytes bytes((std::istreambuf_iterator<char>(input)), {});
        CHECK(bytes.size() == ref.size);
        CHECK(cypsend::toHex(cypsend::blake3(bytes)) == ref.blake3Hash);
    }
};
// A wire-level hostile peer still uses the genuine CyPSend sender. It advertises a matching
// request/offer name but sends a different file, so the adapter must reject and change sources.
struct DishonestSource : std::enable_shared_from_this<DishonestSource> {
    using Json = cyptchat::detail::Json;
    struct Request {
        Json value;
        std::shared_ptr<cyptchat::detail::FramedChannel> channel;
    };
    std::shared_ptr<cytransport::ITransportBackend> backend;
    std::shared_ptr<cytransport::IPeerSession> peer;
    cypsend::TransferManager manager;
    std::filesystem::path wrongFile;
    std::mutex mutex;
    std::vector<Request> requests;
    std::vector<std::shared_ptr<cyptchat::detail::FramedChannel>> channels;
    unsigned fetches{};
    unsigned probes{};
    bool available{true};
    std::vector<Request> authorizationQueries;
    std::function<void(const Request&)> onAuthorizationQuery;
    DishonestSource(std::shared_ptr<cytransport::ITransportBackend> b,
                    std::shared_ptr<cytransport::IPeerSession> p, std::filesystem::path file)
        : backend(std::move(b)), peer(std::move(p)), manager([] {
              cypsend::TransferConfig config;
              config.hasherFactory = cypsend::makeBlake3HasherFactory();
              return config;
          }()),
          wrongFile(std::move(file)) {}
    void start() {
        CHECK(manager.attach(backend));
        std::weak_ptr<DishonestSource> weak = shared_from_this();
        CHECK(backend->registerProtocolHandler(
            "cyptchat/attachment/1", [weak](const auto&, const auto& stream) {
                if (auto self = weak.lock()) {
                    auto holder = std::make_shared<std::weak_ptr<cyptchat::detail::FramedChannel>>();
                    auto channel = cyptchat::detail::FramedChannel::create(
                        stream,
                        [weak, holder](const Json& j) {
                            if (auto current = weak.lock()) {
                                std::lock_guard lock(current->mutex);
                                if (auto c = holder->lock())
                                    current->requests.push_back({j, std::move(c)});
                            }
                        },
                        [](auto) {});
                    *holder = channel;
                    std::lock_guard lock(self->mutex);
                    self->channels.push_back(std::move(channel));
                }
            }));
    }
    void pump() {
        std::vector<Request> ready;
        {
            std::lock_guard lock(mutex);
            ready.swap(requests);
        }
        for (const auto& r : ready) {
            if (!r.channel->open())
                continue;
            if (r.value.at(0) == 2) {
                ++probes;
                r.channel->send(Json::array({3, r.value.at(1), available}));
            } else if (r.value.at(0) == 0) {
                ++fetches;
                (void)manager.send(peer, cypsend::SendRequest{{wrongFile},
                                                              "cyptchat/" + r.value.at(1).get<std::string>() +
                                                                  "/" + r.value.at(3).get<std::string>()});
            } else if (r.value.at(0) == 4) {
                authorizationQueries.push_back(r);
                if (onAuthorizationQuery)
                    onAuthorizationQuery(r);
            }
        }
    }
    ~DishonestSource() {
        backend->unregisterProtocolHandler("cyptchat/attachment/1");
        manager.shutdown();
        for (const auto& channel : channels)
            channel->close();
    }
};
void attachmentDiscoveryAndFailover() {
    // Discovery finds a replica without any source hint, including when the author lost its file.
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        CHECK(std::filesystem::remove(m.temp.path / "origin" / "objects" / ref.blake3Hash));
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        // Time spent queued before the first pump is not a failed network discovery attempt.
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
        until([&] { return std::filesystem::is_empty(m.temp.path / "client" / "incoming"); },
              [&] { m.pump(); });
        // A downloaded cache is a persisted relay source, without publishFile()/ATTACH_FILES.
        m.b->shutdown();
        m.b = std::make_unique<CyPSendProvider>(*m.f.b, CyPSendProviderOptions{m.temp.path / "client"});
        m.b->attach(m.origin.b);
        m.b->addPeer(m.origin.ba);
        m.a->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls == 2; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
    }
    // A corrupt preferred source refuses the request; a verified replica takes over.
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        {
            std::ofstream corrupt(m.temp.path / "origin" / "objects" / ref.blake3Hash, std::ios::binary);
            corrupt << "damaged";
        }
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
        m.b->clearSource(ref.id);
    }
    // New authenticated sessions joining the discovery window need no explicit source hint.
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        CHECK(std::filesystem::remove(m.temp.path / "origin" / "objects" / ref.blake3Hash));
        m.mirror.ab->close();
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        (void)m.b->pump();
        Network newcomer(m.c, *m.f.b);
        m.replica->attach(newcomer.a);
        m.b->attach(newcomer.b);
        newcomer.connect();
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
    }
    // The host can bound failover even when further sources exist.
    {
        AttachmentMesh m(0, 0, 1);
        const auto ref = m.publish();
        CHECK(std::filesystem::remove(m.temp.path / "origin" / "objects" / ref.blake3Hash));
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls != 0; }, [&] { m.pump(); });
        CHECK(!result.success);
        CHECK(result.error.find("attempts exhausted") != std::string::npos);
        CHECK(calls == 1);
    }
    // A silent preferred source times out. Late offers must not complete the request a second time.
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls != 0; }, [&] { m.pump(false); });
        AttachmentMesh::verify(result, ref);
        for (unsigned i = 0; i < 50; ++i) {
            m.pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(calls == 1);
    }
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        m.a->shutdown();
        const auto wrong = m.temp.path / "wrong.bin";
        {
            std::ofstream output(wrong, std::ios::binary);
            const std::string bytes(static_cast<std::size_t>(ref.size), 'x');
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        auto hostile = std::make_shared<DishonestSource>(m.origin.a, m.origin.ab, wrong);
        hostile->start();
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls != 0; },
              [&] {
                  hostile->pump();
                  m.pump(false);
              });
        CHECK(hostile->fetches == 1);
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
    }
    // Disconnect after the actual CyPSend receive worker opened staging files.
    {
        AttachmentMesh m(4096);
        const auto ref = m.publish(true, 600000);
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return m.receiving(); }, [&] { m.pump(); });
        CHECK(calls == 0);
        m.origin.ab->close();
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
        until([&] { return std::filesystem::is_empty(m.temp.path / "client" / "incoming"); },
              [&] { m.pump(); });
    }
    // An authenticated but stalled transfer is replaced after its inactivity deadline.
    {
        AttachmentMesh m(1);
        const auto ref = m.publish(true, 300000);
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return m.receiving(); }, [&] { m.pump(); });
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
    }
    // Revoking a source switches to another source without revoking the recipient's access.
    {
        AttachmentMesh m(0, 4096);
        const auto ref = m.publish(true, 600000);
        m.b->setSource(ref.id, m.c.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return m.receiving(); }, [&] { m.pump(); });
        (void)commit(m.f.a, MemberRoleAssign{m.c.peerId(), "writer", false});
        replicate(m.f.a, *m.f.b);
        replicate(m.f.a, m.c);
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
    }
    // A local storage failure ends the operation rather than retrying otherwise healthy sources.
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        std::filesystem::create_directory(m.temp.path / "client" / "objects" / ref.blake3Hash);
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls != 0; }, [&] { m.pump(); });
        CHECK(!result.success);
        CHECK(result.error.find("local cache") != std::string::npos);
        CHECK(calls == 1);
    }
    // Exhaustion, cancellation during discovery, and revocation of even a cached request finish once.
    {
        AttachmentMesh m;
        const auto ref = m.publish(false);
        CHECK(std::filesystem::remove(m.temp.path / "origin" / "objects" / ref.blake3Hash));
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls != 0; }, [&] { m.pump(); });
        CHECK(!result.success);
        CHECK(!result.error.empty());
        CHECK(calls == 1);
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        (void)m.b->pump();
        m.b->cancel(ref.id);
        until([&] { return calls == 2; }, [&] { m.pump(); });
        CHECK(!result.success);
        CHECK(result.error == "Cancelled");
        const auto cached = m.publish();
        m.b->download(cached, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return calls == 3; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, cached);
        // No positive availability leak to a revoked peer, even with the object in the relay cache.
        (void)commit(m.f.a, MemberRoleAssign{m.c.peerId(), "writer", false});
        replicate(m.f.a, *m.f.b);
        replicate(m.f.a, m.c);
        auto promise = std::make_shared<std::promise<cyptchat::detail::Json>>();
        auto future = promise->get_future();
        auto answered = std::make_shared<std::atomic<bool>>(false);
        auto stream = m.mirror.ab->openStream("cyptchat/attachment/1");
        CHECK(stream);
        auto probe = cyptchat::detail::FramedChannel::create(
            stream.value(),
            [promise, answered](const auto& j) {
                if (!answered->exchange(true))
                    promise->set_value(j);
            },
            [](auto) {});
        probe->send(cyptchat::detail::Json::array(
            {2, std::string(32, '0'), cached.id, cached.blake3Hash, cached.size}));
        until([&] { return future.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready; },
              [&] { m.pump(); });
        const auto response = future.get();
        CHECK(response.at(0) == 3);
        CHECK(response.at(1) == std::string(32, '0'));
        CHECK(response.at(2) == false);
        probe->close();
        m.b->download(cached, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        (void)commit(m.f.a, MemberRoleAssign{m.f.b->peerId(), "writer", false});
        replicate(m.f.a, *m.f.b);
        until([&] { return calls == 4; }, [&] { m.pump(); });
        CHECK(!result.success);
        CHECK(result.error == "Access revoked");
        throws([&] { m.b->download(cached, [](auto) {}); });
    }
}
void attachmentResume() {
    constexpr std::uint64_t block = 64 * 1024;
    constexpr std::size_t fileSize = 24 * block;
    // Compare received data and actual second-session traffic, not just a successful callback.
    // Repeat with one damaged block, and with a source losing its channel rights mid-transfer.
    for (const unsigned scenario : {0U, 1U, 2U}) {
        const bool corrupt = scenario == 1, revokeSource = scenario == 2;
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(revokeSource ? 0 : 512 * 1024, revokeSource ? 512 * 1024 : 0, 8, true,
                         [&](const auto& p) { seen.push_back(p); });
        const auto ref = m.publish(true, fileSize);
        const auto originalPeer = revokeSource ? m.c.peerId() : m.f.a.peerId();
        const auto replacementPeer = revokeSource ? m.f.a.peerId() : m.c.peerId();
        m.b->setSource(ref.id, originalPeer);
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until(
            [&] {
                return std::any_of(seen.begin(), seen.end(), [&](const auto& p) {
                    return p.peerId == originalPeer && p.completedBytes >= 4 * block;
                });
            },
            [&] { m.pump(); });
        CHECK(calls == 0);
        if (revokeSource) {
            (void)commit(m.f.a, MemberRoleAssign{m.c.peerId(), "writer", false});
            replicate(m.f.a, *m.f.b);
            replicate(m.f.a, m.c);
        } else
            m.origin.ab->close();
        if (corrupt) {
            std::filesystem::path partial;
            for (const auto& entry :
                 std::filesystem::recursive_directory_iterator(m.temp.path / "client" / "incoming"))
                if (entry.path().filename() == ref.blake3Hash + ".cypsend.part")
                    partial = entry.path();
            CHECK(!partial.empty());
            std::fstream file(partial, std::ios::binary | std::ios::in | std::ios::out);
            CHECK(file.is_open());
            char value{};
            file.read(&value, 1);
            CHECK(value == 1);
            value ^= 0x40;
            file.seekp(0);
            file.write(&value, 1);
            file.flush();
            CHECK(file.good());
        }
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(calls == 1);
        const auto last = std::find_if(seen.rbegin(), seen.rend(), [&](const auto& p) {
            return p.peerId == replacementPeer && p.completedBytes == ref.size;
        });
        CHECK(last != seen.rend());
        CHECK(last->attempt == 2);
        CHECK(last->resumedBytes >= (corrupt ? 3 : 4) * block);
        CHECK(last->resumedBytes + last->wireBytes == ref.size);
        CHECK((revokeSource ? m.origin.ab : m.mirror.ab)->metrics().bytesSent < ref.size);
        until([&] { return std::filesystem::is_empty(m.temp.path / "client" / "incoming"); },
              [&] { m.pump(); });
    }
    // Losing the first source after native commit but before the host consumes completion also
    // preserves the complete staged file: the new source exchanges a manifest but no file payload.
    {
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(2 * 1024 * 1024, 0, 8, true, [&](const auto& p) { seen.push_back(p); });
        const auto ref = m.publish(true, fileSize);
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until([&] { return m.receiving(); }, [&] { m.pump(); });
        until(
            [&] {
                for (const auto& entry :
                     std::filesystem::recursive_directory_iterator(m.temp.path / "client" / "incoming"))
                    if (entry.path().filename() == ref.blake3Hash && entry.is_regular_file())
                        return true;
                return false;
            },
            [&] {
                (void)m.a->pump();
                (void)m.replica->pump();
            });
        CHECK(calls == 0);
        m.origin.ab->close();
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        const auto last = std::find_if(seen.rbegin(), seen.rend(), [&](const auto& p) {
            return p.peerId == m.c.peerId() && p.completedBytes == ref.size;
        });
        CHECK(last != seen.rend());
        CHECK(last->resumedBytes == ref.size);
        CHECK(last->wireBytes == 0);
        CHECK(m.mirror.ab->metrics().bytesSent < block);
        CHECK(calls == 1);
    }
    // Hosts may disable block reuse; the same failover then transfers the full payload.
    {
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(512 * 1024, 0, 8, false, [&](const auto& p) { seen.push_back(p); });
        const auto ref = m.publish(true, fileSize);
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until(
            [&] {
                return std::any_of(seen.begin(), seen.end(),
                                   [&](const auto& p) { return p.completedBytes >= 2 * block; });
            },
            [&] { m.pump(); });
        m.origin.ab->close();
        until([&] { return calls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        const auto last = std::find_if(seen.rbegin(), seen.rend(), [&](const auto& p) {
            return p.peerId == m.c.peerId() && p.completedBytes == ref.size;
        });
        CHECK(last != seen.rend());
        CHECK(last->resumedBytes == 0);
        CHECK(last->wireBytes == ref.size);
        CHECK(m.mirror.ab->metrics().bytesSent >= ref.size);
        CHECK(calls == 1);
    }
    // Same-content operations retain independent staging and writer barriers during failover.
    {
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(512 * 1024, 0, 8, true, [&](const auto& p) { seen.push_back(p); });
        const auto ref = m.publish(true, fileSize);
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned first = 0, second = 0;
        TransferResult left, right;
        m.b->download(ref, [&](auto r) {
            left = std::move(r);
            ++first;
        });
        m.b->download(ref, [&](auto r) {
            right = std::move(r);
            ++second;
        });
        const auto resumedOperations = [&](const std::string& peer, std::uint64_t minimum, bool complete) {
            std::set<std::string> result;
            for (const auto& p : seen)
                if (p.peerId == peer && p.completedBytes >= minimum &&
                    (!complete || (p.completedBytes == ref.size && p.resumedBytes > 0)))
                    result.insert(p.operationId);
            return result.size();
        };
        until([&] { return resumedOperations(m.f.a.peerId(), 2 * block, false) == 2; }, [&] { m.pump(); });
        CHECK(first == 0 && second == 0);
        m.origin.ab->close();
        until([&] { return first != 0 && second != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(left, ref);
        AttachmentMesh::verify(right, ref);
        CHECK(first == 1 && second == 1);
        CHECK(resumedOperations(m.c.peerId(), ref.size, true) == 2);
        until([&] { return std::filesystem::is_empty(m.temp.path / "client" / "incoming"); },
              [&] { m.pump(); });
    }
    // Retained partial data is discarded on explicit cancellation or recipient revocation.
    for (const bool revoke : {false, true}) {
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(512 * 1024, 0, 8, true, [&](const auto& p) { seen.push_back(p); });
        const auto ref = m.publish(true, fileSize);
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned calls = 0;
        TransferResult result;
        m.b->download(ref, [&](auto r) {
            result = std::move(r);
            ++calls;
        });
        until(
            [&] {
                return std::any_of(seen.begin(), seen.end(),
                                   [&](const auto& p) { return p.completedBytes >= 2 * block; });
            },
            [&] { m.pump(); });
        if (revoke) {
            (void)commit(m.f.a, MemberRoleAssign{m.f.b->peerId(), "writer", false});
            replicate(m.f.a, *m.f.b);
        } else
            m.b->cancel(ref.id);
        until([&] { return calls != 0; }, [&] { m.pump(); });
        CHECK(!result.success);
        CHECK(result.error == (revoke ? "Access revoked" : "Cancelled"));
        CHECK(calls == 1);
        CHECK(
            std::none_of(seen.begin(), seen.end(), [&](const auto& p) { return p.peerId == m.c.peerId(); }));
        until([&] { return std::filesystem::is_empty(m.temp.path / "client" / "incoming"); },
              [&] { m.pump(); });
        CHECK(!std::filesystem::exists(m.temp.path / "client" / "objects" / ref.blake3Hash));
    }
}
void attachmentRestart() {
    constexpr std::uint64_t block = 64 * 1024;
    constexpr std::size_t fileSize = 24 * block;
    // Recreate both the provider and its disk-backed Engine, including their actual SQLite handles.
    for (unsigned scenario = 0; scenario < 12; ++scenario) {
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(
            512 * 1024, 0, 8, true, [&](const auto& p) { seen.push_back(p); }, true, scenario != 6);
        const auto ref = m.publish(true, fileSize);
        const auto message = m.f.b->history("general", Hlc::maximum(), 1).front().id;
        m.b->setSource(ref.id, m.f.a.peerId());
        unsigned oldCalls = 0;
        TransferResult oldResult;
        m.b->download(ref, [&](auto r) {
            oldResult = std::move(r);
            ++oldCalls;
        });
        until(
            [&] {
                return std::any_of(seen.begin(), seen.end(),
                                   [&](const auto& p) { return p.completedBytes >= 4 * block; });
            },
            [&] { m.pump(); });
        CHECK(oldCalls == 0);
        const auto operation = seen.back().operationId;
        m.b->shutdown();
        CHECK(oldCalls == 1);
        CHECK(!oldResult.success);
        CHECK((oldResult.error.find("saved for restart") != std::string::npos) == (scenario != 6));
        m.b.reset();
        m.f.b.reset();
        m.origin.ab->close(); // Recovery must find the other source, not the interrupted session.
        if (scenario == 1) {
            std::filesystem::path partial;
            for (const auto& entry :
                 std::filesystem::recursive_directory_iterator(m.temp.path / "client" / "incoming"))
                if (entry.path().filename() == ref.blake3Hash + ".cypsend.part")
                    partial = entry.path();
            CHECK(!partial.empty());
            std::fstream file(partial, std::ios::binary | std::ios::in | std::ios::out);
            char value{};
            file.read(&value, 1);
            CHECK(value == 1);
            value ^= 0x40;
            file.seekp(0);
            file.write(&value, 1);
            file.flush();
            CHECK(file.good());
        }
        if (scenario == 2)
            (void)commit(m.f.a, MemberRoleAssign{identity(2).peerId(), "writer", false});
        if (scenario == 3)
            (void)commit(m.f.a, MsgEdit{message, "general", encodeMessageBody("removed attachment", {}),
                                        false, 0, false});
        const auto outside = m.temp.path / "outside";
        if (scenario == 5) {
            std::filesystem::create_directory(outside);
            {
                std::ofstream sentinel(outside / "keep.txt");
                sentinel << "keep";
            }
            cyptchat::test::mutateAttachmentJournal(m.temp.path / "client" / "catalog.db",
                                                    "UPDATE downloads SET staging='../outside'");
        }
        if (scenario == 8) {
            Engine other(identity(7), options(m.f.root));
            throws([&] { CyPSendProvider forbidden(other, {m.temp.path / "client"}); });
            CHECK(!std::filesystem::is_empty(m.temp.path / "client" / "incoming"));
        }
        const auto root = scenario == 7 ? identity(9).publicKey() : m.f.root;
        m.f.b = std::make_unique<Engine>(
            identity(2),
            options(root, scenario == 10 ? std::filesystem::path(":memory:") : m.temp.path / "engine.db"));
        if (scenario == 2 || scenario == 3)
            replicate(m.f.a, *m.f.b);
        CyPSendProviderOptions settings{m.temp.path / "client"};
        settings.resumeAfterRestart = scenario != 11;
        settings.onProgress = [&](const auto& p) { seen.push_back(p); };
        m.b = std::make_unique<CyPSendProvider>(*m.f.b, settings);
        if (scenario == 10) {
            CHECK(m.b->resumableDownloads().empty());
            CHECK(!std::filesystem::is_empty(m.temp.path / "client" / "incoming"));
            throws([&] { m.b->resumeDownload(operation, [](auto) {}); });
            replicate(m.f.a, *m.f.b); // Missing history defers resumption without discarding its blocks.
        }
        const auto available = m.b->resumableDownloads();
        if ((scenario >= 2 && scenario <= 7 && scenario != 4) || scenario == 11) {
            CHECK(available.empty());
            CHECK(std::filesystem::is_empty(m.temp.path / "client" / "incoming"));
            throws([&] { m.b->resumeDownload(operation, [](auto) {}); });
            if (scenario == 2 || scenario == 7)
                throws([&] { m.b->download(ref, [](auto) {}); });
            if (scenario == 5)
                CHECK(std::filesystem::is_regular_file(outside / "keep.txt"));
            continue;
        }
        CHECK(available.size() == 1);
        CHECK(available.front().operationId == operation);
        CHECK(available.front().location.messageId == message);
        CHECK(available.front().location.attachment.blake3Hash == ref.blake3Hash);
        throws([&] { CyPSendProvider second(*m.f.b, settings); }); // One cache writer, even before resume.
        if (scenario == 4) {
            m.b->cancel(ref.id);
            CHECK(m.b->resumableDownloads().empty());
            CHECK(std::filesystem::is_empty(m.temp.path / "client" / "incoming"));
            m.b->shutdown();
            CyPSendProvider reopened(*m.f.b, settings); // Shutdown releases the lock before destruction.
            CHECK(reopened.resumableDownloads().empty());
            continue;
        }
        if (scenario == 9) {
            unsigned offlineCalls = 0;
            TransferResult offlineResult;
            m.b->resumeDownload(operation, [&](auto r) {
                offlineResult = std::move(r);
                ++offlineCalls;
            });
            until([&] { return offlineCalls != 0; }, [&] { (void)m.b->pump(); });
            CHECK(!offlineResult.success);
            CHECK(offlineCalls == 1);
            CHECK(m.b->resumableDownloads().size() == 1);
            CHECK(!std::filesystem::is_empty(m.temp.path / "client" / "incoming"));
        }
        m.b->attach(m.mirror.b);
        m.b->addPeer(m.mirror.ba);
        unsigned newCalls = 0;
        TransferResult result;
        auto complete = [&](auto r) {
            result = std::move(r);
            ++newCalls;
        };
        if (scenario == 1)
            m.b->download(ref, complete); // Existing API transparently claims the saved operation.
        else
            m.b->resumeDownload(operation, complete);
        CHECK(m.b->resumableDownloads().empty()); // Active operations cannot be claimed twice.
        until([&] { return newCalls != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(newCalls == 1 && oldCalls == 1);
        const auto last = std::find_if(seen.rbegin(), seen.rend(), [&](const auto& p) {
            return p.peerId == m.c.peerId() && p.completedBytes == ref.size;
        });
        CHECK(last != seen.rend());
        CHECK(last->operationId == operation);
        CHECK(last->attempt == 1);
        CHECK(last->resumedBytes >= (scenario == 1 ? 3 : 4) * block);
        CHECK(last->resumedBytes + last->wireBytes == ref.size);
        CHECK(m.mirror.ab->metrics().bytesSent < ref.size);
        CHECK(m.b->resumableDownloads().empty());
        until([&] { return std::filesystem::is_empty(m.temp.path / "client" / "incoming"); },
              [&] { m.pump(); });
        m.b->shutdown();
        CyPSendProvider reopened(*m.f.b, settings);
        CHECK(reopened.resumableDownloads().empty()); // Success removed its durable journal entry.
    }
    // Durable jobs are bounded; cancellation frees capacity without waiting for a restart.
    {
        AttachmentMesh m;
        const auto ref = m.publish();
        m.b->shutdown();
        CyPSendProviderOptions settings{m.temp.path / "client"};
        settings.maximumResumableDownloads = 1;
        m.b = std::make_unique<CyPSendProvider>(*m.f.b, settings);
        unsigned calls = 0;
        m.b->download(ref, [&](auto) { ++calls; });
        throws([&] { m.b->download(ref, [](auto) {}); });
        m.b->cancel(ref.id);
        (void)m.b->pump();
        CHECK(calls == 1);
        m.b->download(ref, [&](auto) { ++calls; });
        m.b->shutdown();
        CHECK(calls == 2);
        CyPSendProvider reopened(*m.f.b, settings);
        CHECK(reopened.resumableDownloads().size() == 1);
        reopened.cancel(ref.id);
        CHECK(reopened.resumableDownloads().empty());
    }
}
int attachmentCrashWriter(const std::filesystem::path& directory, bool paused = false) {
    std::filesystem::create_directories(directory);
    Fixture f;
    (void)commit(f.a, MemberRoleAssign{identity(3).peerId(), "writer", true});
    Engine receiver(identity(2), options(f.root, directory / "engine.db"));
    replicate(f.a, receiver);
    Network network(f.a, receiver);
    CyPSendProviderOptions sourceOptions{directory / "source-cache"};
    sourceOptions.bandwidthBytesPerSecond = 512 * 1024;
    CyPSendProvider source(f.a, sourceOptions);
    CyPSendProviderOptions receiverOptions{directory / "client"};
    bool ready = false;
    CyPSendProvider* receiverProvider = nullptr;
    receiverOptions.onProgress = [&](const auto& p) {
        if (ready || p.completedBytes < 4 * 64 * 1024)
            return;
        for (const auto& entry :
             std::filesystem::recursive_directory_iterator(directory / "client" / "incoming"))
            if (entry.path().filename().string().ends_with(".cypsend.state")) {
                if (paused)
                    receiverProvider->pauseDownload(p.operationId);
                {
                    std::ofstream marker(directory / "ready.tmp", std::ios::binary);
                    marker << p.operationId;
                    marker.flush();
                }
                std::filesystem::rename(directory / "ready.tmp", directory / "ready");
                ready = true;
                return;
            }
    };
    CyPSendProvider sink(receiver, receiverOptions);
    receiverProvider = &sink;
    source.attach(network.a);
    sink.attach(network.b);
    network.connect();
    source.addPeer(network.ab);
    sink.addPeer(network.ba);
    const auto file = directory / "payload.bin";
    {
        std::ofstream output(file, std::ios::binary);
        const std::string bytes(24 * 64 * 1024, 'q');
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto ref = source.publishFile("guild", "general", file, "application/octet-stream");
    (void)f.a.sendMessage("guild", "general", "crash transfer", {ref});
    replicate(f.a, receiver);
    sink.setSource(ref.id, f.a.peerId());
    sink.download(ref, [](auto) {});
    // Parent terminates this process after the ready marker. Destructors/shutdown never run.
    for (;;) {
        (void)source.pump();
        (void)sink.pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
void attachmentCrashRecoveryCase(bool paused) {
    Temp directory;
    CrashProcess process(testExecutable, directory.path, paused);
    until([&] { return std::filesystem::is_regular_file(directory.path / "ready"); }, [] {},
          std::chrono::seconds(20));
    process.kill();
    std::string operation;
    {
        std::ifstream marker(directory.path / "ready");
        marker >> operation;
    }
    CHECK(operation.size() == 32);
    const auto root = identity(1).publicKey();
    Engine receiver(identity(2), options(root, directory.path / "engine.db"));
    Engine replica(identity(3), options(root));
    replicate(receiver, replica);
    const auto ref = receiver.history("general", Hlc::maximum(), 1).front().attachments.front();
    std::vector<AttachmentTransferProgress> seen;
    unsigned automatic = 0;
    CyPSendProviderOptions settings{directory.path / "client"};
    settings.onProgress = [&](const auto& p) { seen.push_back(p); };
    settings.authorizationSynchronized = [](const auto&) { return true; };
    settings.onAutomaticResume = [&](const auto&, auto) { ++automatic; };
    CyPSendProvider sink(receiver, settings), source(replica, {directory.path / "restart-source"});
    CHECK(source.publishFile("guild", "general", directory.path / "payload.bin", ref.mime).blake3Hash ==
          ref.blake3Hash);
    const auto available = sink.resumableDownloads();
    CHECK(available.size() == 1);
    CHECK(available.front().operationId == operation);
    CHECK(available.front().paused == paused);
    CHECK(available.front().persistent);
    Network network(replica, receiver);
    source.attach(network.a);
    sink.attach(network.b);
    network.connect();
    source.addPeer(network.ab);
    sink.addPeer(network.ba);
    if (paused) {
        const auto before = network.ab->metrics().bytesSent;
        for (unsigned i = 0; i < 30; ++i) {
            CHECK(source.pump().empty());
            CHECK(sink.pump().empty());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(seen.empty() && automatic == 0);
        CHECK(network.ab->metrics().bytesSent == before);
        throws([&] { sink.download(ref, [](auto) {}); });
    }
    unsigned calls = 0;
    TransferResult result;
    sink.resumeDownload(operation, [&](auto value) {
        result = std::move(value);
        ++calls;
    });
    auto pump = [&] {
        const auto a = source.pump(), b = sink.pump();
        if (!a.empty() || !b.empty())
            throw std::runtime_error("Crash recovery provider diagnostic");
    };
    until([&] { return calls != 0; }, pump);
    AttachmentMesh::verify(result, ref);
    CHECK(calls == 1);
    CHECK(!seen.empty());
    CHECK(seen.back().resumedBytes >= 4 * 64 * 1024);
    CHECK(seen.back().resumedBytes + seen.back().wireBytes == ref.size);
    CHECK(seen.back().operationId == operation);
    CHECK(network.ab->metrics().bytesSent < ref.size);
    CHECK(sink.resumableDownloads().empty());
}
void attachmentCrashRecovery() {
    attachmentCrashRecoveryCase(false);
    attachmentCrashRecoveryCase(true);
}
struct StopAutomaticProvider {
    CyPSendProvider& provider;
    ~StopAutomaticProvider() {
        try {
            provider.shutdown();
        } catch (...) {
        }
    }
};
struct AutomaticResumeFixture {
    std::vector<AttachmentTransferProgress> progress;
    AttachmentMesh mesh;
    AttachmentRef ref;
    std::string operation;
    unsigned oldCalls{};
    AutomaticResumeFixture()
        : mesh(512 * 1024, 0, 8, true, [this](const auto& p) { progress.push_back(p); }, true) {
        ref = mesh.publish(true, 24 * 64 * 1024);
        mesh.b->setSource(ref.id, mesh.f.a.peerId());
        mesh.b->download(ref, [this](auto) { ++oldCalls; });
        until([&] { return !progress.empty() && progress.back().completedBytes >= 4 * 64 * 1024; },
              [&] { mesh.pump(); });
        operation = progress.back().operationId;
        mesh.b->shutdown();
        CHECK(oldCalls == 1);
        mesh.b.reset();
        mesh.f.b.reset();
        mesh.f.b = std::make_unique<Engine>(identity(2), options(mesh.f.root, mesh.temp.path / "engine.db"));
        progress.clear();
        // The authority remains connected for ACL freshness but has no local copy in this cache.
        mesh.a->shutdown();
        CyPSendProviderOptions authority{mesh.temp.path / "authority"};
        authority.automaticResume = false;
        mesh.a = std::make_unique<CyPSendProvider>(mesh.f.a, authority);
        mesh.a->attach(mesh.origin.a);
        mesh.a->addPeer(mesh.origin.ab);
    }
    CyPSendProviderOptions settings() {
        CyPSendProviderOptions value{mesh.temp.path / "client"};
        value.onProgress = [this](const auto& p) { progress.push_back(p); };
        value.automaticRetryMinimum = std::chrono::milliseconds(120);
        value.automaticRetryMaximum = std::chrono::milliseconds(480);
        value.discoveryTimeout = std::chrono::milliseconds(500);
        return value;
    }
    void attach(bool authority = true, bool source = true) {
        if (authority) {
            mesh.b->attach(mesh.origin.b);
            mesh.b->addPeer(mesh.origin.ba);
        }
        if (source) {
            mesh.b->attach(mesh.mirror.b);
            mesh.b->addPeer(mesh.mirror.ba);
        }
    }
    template <class Step> void observeFor(std::chrono::milliseconds interval, Step step) {
        const auto end = std::chrono::steady_clock::now() + interval;
        while (std::chrono::steady_clock::now() < end) {
            step();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    void verify(const TransferResult& result) {
        AttachmentMesh::verify(result, ref);
        CHECK(oldCalls == 1);
        const auto last = std::find_if(progress.rbegin(), progress.rend(), [&](const auto& p) {
            return p.peerId == mesh.c.peerId() && p.completedBytes == ref.size;
        });
        CHECK(last != progress.rend());
        CHECK(last->operationId == operation);
        CHECK(last->resumedBytes >= 4 * 64 * 1024);
        CHECK(last->resumedBytes + last->wireBytes == ref.size);
        CHECK(mesh.b->resumableDownloads().empty());
    }
};
void automaticAttachmentResume() {
    // A fresh authority frontier is ahead of the old on-disk ACL. Real TransportSync must catch up
    // before any automatic source request, without a host loop over resumableDownloads().
    {
        AutomaticResumeFixture s;
        (void)commit(s.mesh.f.a,
                     RoleUpsert{{"new-role", "guild", "New control", {}, permissions::VIEW_CHANNEL}});
        CHECK(s.mesh.f.a.authorizationHead("guild") != s.mesh.f.b->authorizationHead("guild"));
        unsigned successes = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.onAutomaticResume = [&](const auto& id, auto r) {
            if (id != s.operation)
                throw std::runtime_error("Wrong restored operation");
            if (r.success) {
                ++successes;
                result = std::move(r);
            }
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        const auto before = s.mesh.mirror.ab->metrics().bytesSent;
        s.observeFor(std::chrono::milliseconds(150), [&] { s.mesh.pump(); });
        CHECK(successes == 0);
        CHECK(s.progress.empty());
        CHECK(s.mesh.mirror.ab->metrics().bytesSent == before);
        CHECK(s.mesh.b->resumableDownloads().size() == 1);
        TransportSync authority(s.mesh.f.a, {BackfillPolicy::None}),
            client(*s.mesh.f.b, {BackfillPolicy::None});
        authority.attach(s.mesh.origin.a);
        client.attach(s.mesh.origin.b);
        authority.connect(s.mesh.origin.ab);
        until([&] { return successes != 0; },
              [&] {
                  (void)authority.pump();
                  (void)client.pump();
                  s.mesh.pump();
              });
        CHECK(s.mesh.f.b->authorizationHead("guild") == s.mesh.f.a.authorizationHead("guild"));
        CHECK(successes == 1);
        s.verify(result);
        s.observeFor(std::chrono::milliseconds(30), [&] { s.mesh.pump(); });
        CHECK(successes == 1);
    }
    // A generic readiness callback supports hosts using files/services, with no Sync dependency.
    {
        AutomaticResumeFixture s;
        bool ready = false;
        unsigned successes = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.authorizationSynchronized = [&](const auto& guild) { return guild == "guild" && ready; };
        settings.onAutomaticResume = [&](const auto&, auto r) {
            if (r.success) {
                ++successes;
                result = std::move(r);
            }
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach(false);
        const auto before = s.mesh.mirror.ab->metrics().bytesSent;
        s.observeFor(std::chrono::milliseconds(30), [&] { s.mesh.pump(); });
        CHECK(s.progress.empty());
        CHECK(s.mesh.mirror.ab->metrics().bytesSent == before);
        ready = true;
        until([&] { return successes != 0; }, [&] { s.mesh.pump(); });
        CHECK(successes == 1);
        s.verify(result);
    }
    // No source at startup: negative availability must not start a fetch, and failed scans back off.
    // The already connected source becomes available later; no manual resume call is made.
    {
        AutomaticResumeFixture s;
        s.mesh.replica->shutdown();
        auto source = std::make_shared<DishonestSource>(
            s.mesh.mirror.a, s.mesh.mirror.ab, s.mesh.temp.path / "mirror" / "objects" / s.ref.blake3Hash);
        source->available = false;
        source->start();
        unsigned successes = 0, failures = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.onAutomaticResume = [&](const auto&, auto r) {
            if (r.success) {
                ++successes;
                result = std::move(r);
            } else
                ++failures;
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        auto pump = [&] {
            (void)s.mesh.a->pump();
            source->pump();
            (void)s.mesh.b->pump();
        };
        until([&] { return failures != 0; }, pump);
        CHECK(source->fetches == 0);
        CHECK(source->probes > 0);
        CHECK(s.mesh.b->resumableDownloads().size() == 1);
        const auto probes = source->probes;
        s.observeFor(std::chrono::milliseconds(50), pump);
        CHECK(source->probes == probes);
        source->available = true;
        until([&] { return successes != 0; }, pump);
        CHECK(successes == 1);
        CHECK(source->fetches == 1);
        s.verify(result);
    }
    // Revocation while offline remains blocked by the fresh-head barrier, then removes the job.
    {
        AutomaticResumeFixture s;
        (void)commit(s.mesh.f.a, MemberRoleAssign{s.mesh.f.b->peerId(), "writer", false});
        unsigned callbacks = 0;
        auto settings = s.settings();
        settings.onAutomaticResume = [&](const auto&, auto) { ++callbacks; };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        const auto before = s.mesh.mirror.ab->metrics().bytesSent;
        s.observeFor(std::chrono::milliseconds(100), [&] { s.mesh.pump(); });
        CHECK(s.progress.empty());
        CHECK(s.mesh.mirror.ab->metrics().bytesSent == before);
        replicate(s.mesh.f.a, *s.mesh.f.b);
        (void)s.mesh.b->pump();
        CHECK(s.mesh.b->resumableDownloads().empty());
        CHECK(std::filesystem::is_empty(s.mesh.temp.path / "client" / "incoming"));
        CHECK(callbacks == 0);
    }
    // An authenticated relay and an incorrect/stale nonce cannot satisfy the authority barrier.
    {
        AutomaticResumeFixture s;
        s.mesh.a->shutdown();
        auto authority =
            std::make_shared<DishonestSource>(s.mesh.origin.a, s.mesh.origin.ab, s.mesh.temp.path / "unused");
        authority->available = false;
        authority->start();
        unsigned successes = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.onAutomaticResume = [&](const auto&, auto r) {
            if (r.success) {
                ++successes;
                result = std::move(r);
            }
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        auto pump = [&] {
            authority->pump();
            (void)s.mesh.replica->pump();
            (void)s.mesh.b->pump();
        };
        until([&] { return !authority->authorizationQueries.empty(); }, pump);
        const auto query = authority->authorizationQueries.front();
        const auto head = s.mesh.f.a.authorizationHead("guild");
        const auto nonce = query.value.at(1);
        auto stream = s.mesh.mirror.ab->openStream("cyptchat/attachment/1");
        CHECK(stream);
        auto relay = cyptchat::detail::FramedChannel::create(stream.value(), [](auto) {}, [](auto) {});
        relay->send(cyptchat::detail::Json::array({5, nonce, "guild", head.revision, head.eventId}));
        query.channel->send(
            cyptchat::detail::Json::array({5, std::string(32, '0'), "guild", head.revision, head.eventId}));
        const auto before = s.mesh.mirror.ab->metrics().bytesSent;
        s.observeFor(std::chrono::milliseconds(30), pump);
        CHECK(successes == 0);
        CHECK(s.progress.empty());
        CHECK(s.mesh.mirror.ab->metrics().bytesSent == before);
        query.channel->send(cyptchat::detail::Json::array({5, nonce, "guild", head.revision, head.eventId}));
        until([&] { return successes != 0; }, pump);
        CHECK(successes == 1);
        s.verify(result);
    }
}
void automaticResumeLifecycle() {
    // Explicit opt-out preserves the manual API; a waiting saved job can be cancelled permanently.
    for (const bool disabled : {false, true}) {
        AutomaticResumeFixture s;
        unsigned callbacks = 0, manual = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.automaticResume = !disabled;
        settings.onAutomaticResume = [&](const auto&, auto) { ++callbacks; };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        const auto bytes = s.mesh.mirror.ab->metrics().bytesSent;
        if (disabled) {
            s.observeFor(std::chrono::milliseconds(50), [&] { s.mesh.pump(); });
            CHECK(s.progress.empty());
            CHECK(s.mesh.mirror.ab->metrics().bytesSent == bytes);
            CHECK(s.mesh.b->resumableDownloads().size() == 1);
            s.mesh.b->resumeDownload(s.operation, [&](auto r) {
                result = std::move(r);
                ++manual;
            });
            until([&] { return manual != 0; }, [&] { s.mesh.pump(); });
            s.verify(result);
            CHECK(callbacks == 0);
        } else {
            (void)s.mesh.b->pump(); // Query sent; authority has not answered yet.
            s.mesh.b->cancel(s.ref.id);
            s.observeFor(std::chrono::milliseconds(50), [&] { s.mesh.pump(); });
            CHECK(s.mesh.b->resumableDownloads().empty());
            CHECK(std::filesystem::is_empty(s.mesh.temp.path / "client" / "incoming"));
            CHECK(s.mesh.mirror.ab->metrics().bytesSent == bytes);
            CHECK(callbacks == 0);
        }
    }
    // An active automatic run pauses when its authority connection is lost. A new session must
    // establish a new nonce-bound frontier before the same operation resumes its growing bitfield.
    {
        AutomaticResumeFixture s;
        s.mesh.replica->shutdown();
        CyPSendProviderOptions sourceOptions{s.mesh.temp.path / "mirror"};
        sourceOptions.bandwidthBytesPerSecond = 512 * 1024;
        sourceOptions.automaticResume = false;
        s.mesh.replica = std::make_unique<CyPSendProvider>(s.mesh.c, sourceOptions);
        s.mesh.replica->attach(s.mesh.mirror.a);
        s.mesh.replica->addPeer(s.mesh.mirror.ab);
        unsigned successes = 0, authorizationWaits = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.onAutomaticResume = [&](const auto&, auto r) {
            if (r.success) {
                ++successes;
                result = std::move(r);
            } else if (r.error == "Automatic resume is waiting for synchronized authorization")
                ++authorizationWaits;
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        until(
            [&] {
                return std::any_of(s.progress.begin(), s.progress.end(), [&](const auto& p) {
                    return p.peerId == s.mesh.c.peerId() && p.wireBytes >= 64 * 1024;
                });
            },
            [&] { s.mesh.pump(); });
        CHECK(successes == 0);
        s.mesh.origin.ab->close();
        until([&] { return authorizationWaits != 0; }, [&] { s.mesh.pump(); });
        CHECK(s.mesh.b->resumableDownloads().size() == 1);
        s.observeFor(std::chrono::milliseconds(30), [&] { s.mesh.pump(); });
        CHECK(successes == 0);
        Network reconnect(s.mesh.f.a, *s.mesh.f.b);
        s.mesh.a->attach(reconnect.a);
        s.mesh.b->attach(reconnect.b);
        reconnect.connect();
        until([&] { return successes != 0; }, [&] { s.mesh.pump(); });
        CHECK(successes == 1);
        s.verify(result);
    }
    // Startup honors the existing concurrency budget across distinct persisted jobs.
    {
        AutomaticResumeFixture s;
        const auto other = s.mesh.publish();
        CyPSendProviderOptions preparation{s.mesh.temp.path / "client"};
        preparation.automaticResume = false;
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, preparation);
        s.mesh.b->download(other, [](auto) {});
        s.mesh.b->shutdown();
        CHECK(std::filesystem::remove(s.mesh.temp.path / "authority" / "objects" / other.blake3Hash));
        unsigned successes = 0;
        std::set<std::string> completed;
        std::string first;
        bool overlap = false;
        auto settings = s.settings();
        settings.maximumConcurrentTransfers = 1;
        settings.onProgress = [&](const auto& p) {
            if (first.empty())
                first = p.operationId;
            if (p.operationId != first && completed.empty())
                overlap = true;
        };
        settings.onAutomaticResume = [&](const auto& id, auto r) {
            if (r.success) {
                ++successes;
                completed.insert(id);
            }
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        CHECK(s.mesh.b->resumableDownloads().size() == 2);
        s.attach();
        until([&] { return successes == 2; }, [&] { s.mesh.pump(); });
        CHECK(completed.size() == 2);
        CHECK(completed.contains(s.operation));
        CHECK(!overlap);
        CHECK(s.mesh.b->resumableDownloads().empty());
    }
}
void manualAttachmentPause() {
    constexpr std::uint64_t block = 64 * 1024;
    // Pause a real receive worker, immediately resume (including its draining writer), and reuse
    // verified blocks from another source. Also prove that suspension releases a concurrency slot.
    for (bool exerciseCapacity : {false, true}) {
        std::vector<AttachmentTransferProgress> seen;
        AttachmentMesh m(512 * 1024, 0, 8, true, [&](const auto& p) { seen.push_back(p); });
        const auto ref = m.publish(true, 24 * block);
        const auto other = m.publish();
        m.b->shutdown();
        CyPSendProviderOptions settings{m.temp.path / "client"};
        settings.maximumConcurrentTransfers = 1;
        settings.resumeOnSourceChange = exerciseCapacity; // Manual resume is a separate policy.
        settings.onProgress = [&](const auto& p) { seen.push_back(p); };
        settings.authorizationSynchronized = [](const auto&) { return true; };
        unsigned automatic = 0, paused = 0, resumed = 0, otherCalls = 0;
        TransferResult result;
        settings.onAutomaticResume = [&](const auto&, auto) { ++automatic; };
        m.b = std::make_unique<CyPSendProvider>(*m.f.b, settings);
        StopAutomaticProvider stop{*m.b};
        m.b->attach(m.origin.b);
        m.b->addPeer(m.origin.ba);
        m.b->attach(m.mirror.b);
        m.b->addPeer(m.mirror.ba);
        m.b->setSource(ref.id, m.f.a.peerId());
        m.b->download(ref, [&](auto value) {
            CHECK(!value.success && value.error == "Download paused");
            ++paused;
        });
        until([&] { return !seen.empty() && seen.back().completedBytes >= 4 * block; }, [&] { m.pump(); });
        const auto operation = seen.back().operationId;
        m.b->pauseDownload(operation);
        m.b->pauseDownload(operation); // Idempotent, without consuming another completion.
        const auto saved = m.b->resumableDownloads();
        CHECK(saved.size() == 1 && saved.front().operationId == operation);
        CHECK(saved.front().paused && saved.front().persistent);
        throws([&] { m.b->download(ref, [](auto) {}); });
        throws([&] { m.b->pauseDownload("unknown operation"); });
        if (exerciseCapacity) {
            m.b->setSource(other.id, m.c.peerId());
            m.b->download(other, [&](auto value) {
                AttachmentMesh::verify(value, other);
                ++otherCalls;
            });
            throws([&] { m.b->resumeDownload(operation, [](auto) {}); });
            CHECK(m.b->resumableDownloads().front().paused);
            until([&] { return otherCalls == 1; }, [&] { m.pump(); });
            CHECK(m.b->resumableDownloads().front().paused);
        }
        m.b->setSource(ref.id, m.c.peerId());
        m.b->resumeDownload(operation, [&](auto value) {
            result = std::move(value);
            ++resumed;
        });
        until([&] { return resumed != 0; }, [&] { m.pump(); });
        AttachmentMesh::verify(result, ref);
        CHECK(paused == 1 && resumed == 1 && automatic == 0);
        CHECK(seen.back().operationId == operation);
        CHECK(seen.back().resumedBytes >= 4 * block);
        CHECK(seen.back().wireBytes + seen.back().resumedBytes == ref.size);
        CHECK(m.b->resumableDownloads().empty());
        m.b->pause(ref.id); // Completed/unknown attachments are harmless.
    }
    // A saved partial is manually paused, then both Engine and adapter are recreated. Neither
    // authorization readiness, connected sources nor download(ref) can silently clear its intent.
    {
        AutomaticResumeFixture s;
        unsigned readiness = 0, automatic = 0, resumed = 0;
        TransferResult result;
        auto settings = s.settings();
        settings.authorizationSynchronized = [&](const auto&) {
            ++readiness;
            return true;
        };
        settings.onAutomaticResume = [&](const auto&, auto) { ++automatic; };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        s.mesh.b->pause(s.ref.id);
        CHECK(s.mesh.b->resumableDownloads().front().paused);
        s.mesh.b->shutdown();
        s.mesh.b.reset();
        s.mesh.f.b.reset();
        s.mesh.f.b =
            std::make_unique<Engine>(identity(2), options(s.mesh.f.root, s.mesh.temp.path / "engine.db"));
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        const auto before = s.mesh.mirror.ab->metrics().bytesSent;
        s.observeFor(std::chrono::milliseconds(250), [&] { s.mesh.pump(); });
        CHECK(s.progress.empty() && automatic == 0 && readiness == 0);
        CHECK(s.mesh.mirror.ab->metrics().bytesSent == before);
        const auto saved = s.mesh.b->resumableDownloads();
        CHECK(saved.size() == 1 && saved.front().operationId == s.operation && saved.front().paused);
        throws([&] { s.mesh.b->download(s.ref, [](auto) {}); });
        s.mesh.b->resumeDownload(s.operation, [&](auto value) {
            result = std::move(value);
            ++resumed;
        });
        until([&] { return resumed != 0; }, [&] { s.mesh.pump(); });
        CHECK(resumed == 1 && automatic == 0);
        s.verify(result);
    }
    // Pausing does not grant access: revocation/deletion purge the job and retained blocks.
    for (bool revoke : {false, true}) {
        AutomaticResumeFixture s;
        auto settings = s.settings();
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.mesh.b->pauseDownload(s.operation);
        if (revoke)
            (void)commit(s.mesh.f.a, MemberRoleAssign{s.mesh.f.b->peerId(), "writer", false});
        else
            (void)commit(s.mesh.f.a,
                         MsgDelete{s.mesh.b->resumableDownloads().front().location.messageId, "general"});
        replicate(s.mesh.f.a, *s.mesh.f.b);
        CHECK(s.mesh.b->pump().empty());
        CHECK(s.mesh.b->resumableDownloads().empty());
        CHECK(std::filesystem::is_empty(s.mesh.temp.path / "client" / "incoming"));
        throws([&] { s.mesh.b->resumeDownload(s.operation, [](auto) {}); });
    }
    // Missing history cannot clear a persisted pause through an unsuccessful explicit resume.
    {
        AutomaticResumeFixture s;
        auto settings = s.settings();
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        s.mesh.b->pauseDownload(s.operation);
        s.mesh.b->shutdown();
        s.mesh.b.reset();
        s.mesh.f.b = std::make_unique<Engine>(identity(2), options(s.mesh.f.root));
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        CHECK(s.mesh.b->resumableDownloads().empty());
        throws([&] { s.mesh.b->resumeDownload(s.operation, [](auto) {}); });
        replicate(s.mesh.f.a, *s.mesh.f.b);
        CHECK(s.mesh.b->pump().empty());
        const auto saved = s.mesh.b->resumableDownloads();
        CHECK(saved.size() == 1 && saved.front().paused && saved.front().operationId == s.operation);
        s.mesh.b->cancel(s.ref.id);
    }
    // A host may pause a run that the startup controller has already started, from onProgress.
    {
        AutomaticResumeFixture s;
        s.mesh.replica->shutdown();
        CyPSendProviderOptions source{s.mesh.temp.path / "mirror"};
        source.bandwidthBytesPerSecond = 512 * 1024;
        s.mesh.replica = std::make_unique<CyPSendProvider>(s.mesh.c, source);
        s.mesh.replica->attach(s.mesh.mirror.a);
        s.mesh.replica->addPeer(s.mesh.mirror.ab);
        auto settings = s.settings();
        bool requested = false;
        unsigned paused = 0, resumed = 0;
        TransferResult result;
        settings.onProgress = [&](const auto& p) {
            s.progress.push_back(p);
            if (!requested && p.wireBytes >= block) {
                requested = true;
                s.mesh.b->pauseDownload(p.operationId);
            }
        };
        settings.onAutomaticResume = [&](const auto& id, auto value) {
            CHECK(id == s.operation && !value.success && value.error == "Download paused");
            ++paused;
        };
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        StopAutomaticProvider stop{*s.mesh.b};
        s.attach();
        until([&] { return paused != 0; }, [&] { s.mesh.pump(); });
        const auto updates = s.progress.size();
        s.observeFor(std::chrono::milliseconds(150), [&] { s.mesh.pump(); });
        CHECK(paused == 1 && s.progress.size() == updates);
        CHECK(s.mesh.b->resumableDownloads().front().paused);
        s.mesh.b->resumeDownload(s.operation, [&](auto value) {
            result = std::move(value);
            ++resumed;
        });
        until([&] { return resumed != 0; }, [&] { s.mesh.pump(); });
        CHECK(resumed == 1 && paused == 1);
        s.verify(result);
    }
    // Pauses without restart retention work in memory, and shutdown discards their journal/blocks.
    {
        AttachmentMesh m(0, 0, 8, true, {}, false, false);
        const auto ref = m.publish();
        unsigned paused = 0, resumed = 0;
        StopAutomaticProvider stop{*m.b};
        m.b->download(ref, [&](auto value) {
            if (!value.success && value.error == "Download paused")
                ++paused;
        });
        m.b->download(ref, [&](auto value) {
            if (!value.success && value.error == "Download paused")
                ++paused;
        });
        m.b->pause(ref.id); // All concurrent runs of the reference, even before first dispatch.
        auto saved = m.b->resumableDownloads();
        CHECK(saved.size() == 2);
        CHECK(saved[0].paused && saved[1].paused && !saved[0].persistent && !saved[1].persistent);
        m.b->resumeDownload(saved.front().operationId, [&](auto value) {
            CHECK(value.success);
            ++resumed;
        });
        until([&] { return resumed != 0; }, [&] { m.pump(); });
        CHECK(paused == 2 && resumed == 1);
        CHECK(m.b->resumableDownloads().size() == 1);
        m.b->shutdown();
        CyPSendProvider reopened(*m.f.b, {m.temp.path / "client"});
        CHECK(reopened.resumableDownloads().empty());
        CHECK(std::filesystem::is_empty(m.temp.path / "client" / "incoming"));
    }
}
void attachmentPauseCatalog() {
    // Upgrade a real old nine-column journal, preserve its partials, then persist an explicit pause.
    {
        AutomaticResumeFixture s;
        const auto journal = s.mesh.temp.path / "client" / "catalog.db";
        cyptchat::test::mutateAttachmentJournal(
            journal, "ALTER TABLE downloads DROP COLUMN paused; UPDATE cache_identity SET owner='" +
                         s.mesh.f.b->peerId() + "'; PRAGMA user_version=0;");
        auto settings = s.settings();
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        auto saved = s.mesh.b->resumableDownloads();
        CHECK(saved.size() == 1 && !saved.front().paused && saved.front().operationId == s.operation);
        s.mesh.b->pauseDownload(s.operation);
        s.mesh.b->shutdown();
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, settings);
        CHECK(s.mesh.b->resumableDownloads().front().paused);
        s.mesh.b->cancel(s.ref.id);
        CHECK(s.mesh.b->resumableDownloads().empty());
        s.mesh.b->shutdown();
        CyPSendProvider reopened(*s.mesh.f.b, settings);
        CHECK(reopened.resumableDownloads().empty());
    }
    // Corrupt pause state cannot become an implicit resume; future catalog versions fail closed.
    for (bool future : {false, true}) {
        AutomaticResumeFixture s;
        const auto journal = s.mesh.temp.path / "client" / "catalog.db";
        cyptchat::test::mutateAttachmentJournal(
            journal, future ? "PRAGMA user_version=99;"
                            : "PRAGMA ignore_check_constraints=ON; UPDATE downloads SET paused=2;");
        if (future) {
            throws([&] { CyPSendProvider rejected(*s.mesh.f.b, s.settings()); });
            cyptchat::test::mutateAttachmentJournal(journal, "PRAGMA user_version=2;");
        }
        s.mesh.b = std::make_unique<CyPSendProvider>(*s.mesh.f.b, s.settings());
        StopAutomaticProvider stop{*s.mesh.b};
        if (future)
            CHECK(s.mesh.b->resumableDownloads().size() == 1);
        else {
            CHECK(s.mesh.b->resumableDownloads().empty());
            CHECK(std::filesystem::is_empty(s.mesh.temp.path / "client" / "incoming"));
        }
    }
}
void realAttachments() {
    Temp temp;
    Fixture f;
    Network network(f.a, *f.b);
    CyPSendProvider a(f.a, {temp.path / "a"}), b(*f.b, {temp.path / "b"});
    a.attach(network.a);
    b.attach(network.b);
    network.connect();
    a.addPeer(network.ab);
    b.addPeer(network.ba);
    Bytes content(200000);
    for (std::size_t i = 0; i < content.size(); ++i)
        content[i] = static_cast<std::uint8_t>(i % 251);
    const auto source = temp.path / "source.bin";
    {
        std::ofstream out(source, std::ios::binary);
        out.write(reinterpret_cast<const char*>(content.data()),
                  static_cast<std::streamsize>(content.size()));
    }
    const auto ref = a.publishFile("guild", "general", source, "application/octet-stream");
    CHECK(ref.blake3Hash == cypsend::toHex(cypsend::blake3(content)));
    (void)f.a.sendMessage("guild", "general", "real transfer", {ref});
    replicate(f.a, *f.b);
    b.setSource(ref.id, f.a.peerId());
    bool completed = false;
    TransferResult result;
    b.download(ref, [&](TransferResult r) {
        result = std::move(r);
        completed = true;
    });
    auto pump = [&] {
        for (const auto& error : a.pump())
            throw std::runtime_error(error);
        for (const auto& error : b.pump())
            throw std::runtime_error(error);
    };
    until([&] { return completed; }, pump, std::chrono::seconds(15));
    CHECK(result.success);
    std::ifstream input(result.path, std::ios::binary);
    Bytes received((std::istreambuf_iterator<char>(input)), {});
    CHECK(received == content);
    cypsend::TransferConfig config;
    config.hasherFactory = cypsend::makeBlake3HasherFactory();
    cypsend::TransferManager unsolicited(config);
    auto offer = unsolicited.send(network.ab, source);
    until([&] { return cypsend::isFinished(offer->state()); }, pump);
    CHECK(offer->state() != cypsend::TransferState::Completed);
    unsolicited.shutdown();
    a.shutdown();
    b.shutdown();
    CyPSendProvider restarted(f.a, {temp.path / "a"}), fresh(*f.b, {temp.path / "fresh"});
    restarted.attach(network.a);
    fresh.attach(network.b);
    restarted.addPeer(network.ab);
    fresh.addPeer(network.ba);
    bool restored = false;
    TransferResult restoredResult;
    fresh.download(ref, [&](TransferResult value) {
        restoredResult = std::move(value);
        restored = true;
    });
    auto restoredPump = [&] {
        (void)restarted.pump();
        (void)fresh.pump();
    };
    until([&] { return restored; }, restoredPump);
    CHECK(restoredResult.success);
    CyPSendProvider cancelClient(*f.b, {temp.path / "cancel"});
    fresh.shutdown();
    cancelClient.attach(network.b);
    cancelClient.addPeer(network.ba);
    bool cancelled = false;
    cancelClient.download(ref, [&](TransferResult value) { cancelled = !value.success; });
    cancelClient.cancel(ref.id);
    (void)cancelClient.pump();
    CHECK(cancelled);
    (void)commit(f.a, MemberRoleAssign{f.b->peerId(), "writer", false});
    replicate(f.a, *f.b);
    throws([&] { cancelClient.download(ref, [](auto) {}); });
}
#endif
#ifdef CYPTCHAT_TEST_RTC
void realRtc() {
    Fixture f;
    Network network(f.a, *f.b);
    std::atomic<unsigned> audio{}, camera{}, screen{}, reverseCamera{};
    std::mutex mutex;
    Bytes lastAudio, lastVideo;
    CyRtcProviderOptions leftOptions, rightOptions;
    leftOptions.onFrame = [&](const RtcMediaFrame& frame) {
        if (frame.track == RtcTrack::Screen)
            ++screen;
        if (frame.track == RtcTrack::Camera)
            ++reverseCamera;
    };
    rightOptions.onFrame = [&](const RtcMediaFrame& frame) {
        std::lock_guard lock(mutex);
        if (frame.track == RtcTrack::Voice) {
            lastAudio = frame.payload;
            ++audio;
        }
        if (frame.track == RtcTrack::Camera) {
            lastVideo = frame.payload;
            ++camera;
        }
    };
    CyRtcProvider a(f.a, leftOptions), b(*f.b, rightOptions);
    a.attach(network.a);
    b.attach(network.b);
    network.connect();
    a.addPeer(network.ab);
    b.addPeer(network.ba);
    a.join("voice");
    b.join("voice");
    auto pump = [&] {
        (void)a.pump();
        (void)b.pump();
    };
    until(
        [&] {
            return a.connectedSessions(RtcTrack::Voice) == 1 && b.connectedSessions(RtcTrack::Voice) == 1;
        },
        pump);
    Bytes samples(160, 0x7f);
    CHECK(a.sendAudioFrame(0, samples) == 1);
    until([&] { return audio.load() > 0; }, pump);
    {
        std::lock_guard lock(mutex);
        CHECK(lastAudio == samples);
    }
    a.setCamera("voice", true);
    b.setCamera("voice", true);
    until(
        [&] {
            return a.connectedSessions(RtcTrack::Camera) == 1 && b.connectedSessions(RtcTrack::Camera) == 1;
        },
        pump);
    Bytes pixels(16000, 42);
    CHECK(a.sendVideoFrame(RtcTrack::Camera, 960, true, pixels) == 1);
    until([&] { return camera.load() > 0; }, pump);
    CHECK(b.sendVideoFrame(RtcTrack::Camera, 960, true, pixels) == 1);
    until([&] { return reverseCamera.load() > 0; }, pump);
    {
        std::lock_guard lock(mutex);
        CHECK(lastVideo == pixels);
    }
    b.setScreenShare("voice", true);
    until(
        [&] {
            return a.connectedSessions(RtcTrack::Screen) == 1 && b.connectedSessions(RtcTrack::Screen) == 1;
        },
        pump);
    CHECK(b.sendVideoFrame(RtcTrack::Screen, 1920, true, pixels) == 1);
    until([&] { return screen.load() > 0; }, pump);
    (void)commit(f.a, MemberRoleAssign{f.b->peerId(), "writer", false});
    replicate(f.a, *f.b);
    pump();
    CHECK(a.connectedSessions(RtcTrack::Voice) == 0);
    CHECK(b.connectedSessions(RtcTrack::Voice) == 0);
    throws([&] { (void)b.sendAudioFrame(2000, samples); });
}
#endif
} // namespace
int main(int argc, char** argv) {
    try {
#ifdef CYPTCHAT_TEST_ATTACHMENTS
        if (argc == 3 && (std::string_view(argv[1]) == "--attachment-crash-writer" ||
                          std::string_view(argv[1]) == "--attachment-paused-crash-writer"))
            return attachmentCrashWriter(std::filesystem::absolute(argv[2]),
                                         std::string_view(argv[1]) == "--attachment-paused-crash-writer");
        testExecutable = std::filesystem::absolute(argv[0]);
#else
        (void)argc;
        (void)argv;
#endif
        const std::pair<const char*, void (*)()> tests[] = {
            {"crypto/HLC", cryptoClock},
            {"authority signatures and backdating", authoritySecurity},
            {"multi-hop delegation revocation", delegatedRevocation},
            {"automatic private key rotation", privateRotation},
            {"stable pages/RPC/index", pagesRpcAndIndex},
            {"offline segments and restart", segmentsAndPersistence},
            {"real Loopback authority synchronization", networkAuthority},
#ifdef CYPTCHAT_TEST_ATTACHMENTS
            {"real CyPSend BLAKE3 transfer", realAttachments},
            {"attachment discovery, relay and source failover", attachmentDiscoveryAndFailover},
            {"verified partial-block source resume", attachmentResume},
            {"durable attachment restart and authorization", attachmentRestart},
            {"attachment recovery after process termination", attachmentCrashRecovery},
            {"automatic saved downloads and fresh authorization", automaticAttachmentResume},
            {"automatic resume lifecycle and concurrency", automaticResumeLifecycle},
            {"manual attachment pause, restart and verified resume", manualAttachmentPause},
            {"attachment pause catalog migration and corruption", attachmentPauseCatalog},
#endif
#ifdef CYPTCHAT_TEST_RTC
            {"real CyRTC audio/camera/screen", realRtc},
#endif
        };
        for (const auto& [name, test] : tests) {
            if (argc == 3 && std::string_view(argv[1]) == "--filter" &&
                std::string_view(name).find(argv[2]) == std::string_view::npos)
                continue;
            const auto start = std::chrono::steady_clock::now();
            test();
            std::cout << "PASS " << name << " ("
                      << std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count()
                      << " ms)" << std::endl;
        }
        std::cout << assertions << " assertions passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
