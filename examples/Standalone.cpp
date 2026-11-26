#include <CyPTChat/CyPTChat.hpp>
#include <iostream>

int main() {
    try {
        cyptchat::Identity identity;
        cyptchat::EngineOptions options;
        options.guildRoots["demo"] = identity.publicKey();
        cyptchat::Engine engine(std::move(identity), options);
        const auto guild = engine.create("demo", cyptchat::GuildUpsert{"CyLink"});
        if (engine.ingest(guild).status != cyptchat::EventStatus::Accepted)
            return 1;
        const auto channel = engine.create("demo", cyptchat::ChannelUpsert{{"general", "demo", "general"}});
        if (engine.ingest(channel).status != cyptchat::EventStatus::Accepted)
            return 1;
        cyptchat::FrontendBridge ui(engine);
        std::cout
            << ui.dispatch(
                   R"({"jsonrpc":"2.0","id":1,"method":"message.send","params":{"guildId":"demo","channelId":"general","markdown":"Hello @CyLink!"}})")
            << '\n';
        std::cout
            << ui.dispatch(
                   R"({"jsonrpc":"2.0","id":2,"method":"history.request","params":{"channelId":"general","limit":10}})")
            << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
