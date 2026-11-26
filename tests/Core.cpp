#include <CyPTChat/Core/Engine.hpp>
#include <CyPTChat/Core/Markdown.hpp>
#include <iostream>

int main() {
    try {
        cyptchat::Identity identity;
        cyptchat::EngineOptions options;
        options.guildRoots["core"] = identity.publicKey();
        cyptchat::Engine engine(std::move(identity), options);
        auto genesis = engine.create("core", cyptchat::GuildUpsert{"Core"});
        if (engine.ingest(genesis).status != cyptchat::EventStatus::Accepted)
            return 1;
        auto channel = engine.create("core", cyptchat::ChannelUpsert{{"text", "core", "text"}});
        if (engine.ingest(channel).status != cyptchat::EventStatus::Accepted)
            return 2;
        auto message = engine.sendMessage("core", "text", "**Core** @peer");
        if (!message.authority || !message.authority->approved ||
            engine.historyPage("text", {}, 1).messages.size() != 1)
            return 3;
        if (cyptchat::parseMarkdown("# Heading").children.front().kind != cyptchat::MarkdownKind::Heading)
            return 4;
        std::cout << "Standalone Core passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 5;
    }
}
