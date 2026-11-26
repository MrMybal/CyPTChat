#include <CyPTChat/CyPTChat.hpp>
// Simulate an embedding application's own C dependencies. CyPTChat must use its private symbols.
extern "C" const char* sqlite3_libversion() { return "host-owned SQLite"; }
extern "C" int md_parse(const char*, unsigned, const void*, void*) { return -99; }
extern "C" void crypto_wipe(void*, std::size_t) {}
int main() {
    cyptchat::Identity identity;
    cyptchat::EngineOptions options;
    options.guildRoots["core"] = identity.publicKey();
    cyptchat::Engine engine(std::move(identity), options);
    const auto event = engine.create("core", cyptchat::GuildUpsert{"Standalone Core"});
    if (engine.ingest(event).status != cyptchat::EventStatus::Accepted)
        return 1;
    return cyptchat::parseMarkdown("# Embedded").children.front().kind == cyptchat::MarkdownKind::Heading ? 0
                                                                                                          : 2;
}
