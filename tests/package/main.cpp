#include <CyPTChat/CyPTChat.hpp>
int main() {
    cyptchat::Identity identity;
    cyptchat::EngineOptions options;
    options.guildRoots["installed"] = identity.publicKey();
    cyptchat::Engine engine(std::move(identity), options);
    const auto genesis = engine.create("installed", cyptchat::GuildUpsert{"Installed consumer"});
    if (engine.ingest(genesis).status != cyptchat::EventStatus::Accepted)
        return 1;
    cyptchat::FrontendBridge bridge(engine);
    return bridge.dispatch(
                     R"({"jsonrpc":"2.0","id":1,"method":"channels.list","params":{"guildId":"installed"}})")
                       .find("result") != std::string::npos
               ? 0
               : 1;
}
