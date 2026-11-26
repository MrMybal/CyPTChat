#include <CyPTChat/CyPTChat.hpp>
#include <fstream>
#include <iostream>

#if defined(CYPTCHAT_HAS_SYNC) || defined(CYPTCHAT_HAS_RTC) || defined(CYPTCHAT_HAS_FRONTENDBRIDGE)
#error Unrequested module was exposed to the Attachments consumer
#endif
int main(int argc, char** argv) {
    if (argc != 2)
        return 6;
    cyptchat::Identity identity;
    const auto parent = std::filesystem::weakly_canonical(std::filesystem::absolute(argv[1]));
    const auto directory = parent / ("cyptchat-consumer-" + identity.peerId());
    int status = 1;
    try {
        cyptchat::EngineOptions options;
        options.guildRoots["installed"] = identity.publicKey();
        cyptchat::Engine engine(std::move(identity), options);
        const auto guild = engine.create("installed", cyptchat::GuildUpsert{"Installed attachments"});
        const auto channel =
            engine.create("installed", cyptchat::ChannelUpsert{{"files", "installed", "Files"}});
        if (engine.ingest(guild).status != cyptchat::EventStatus::Accepted ||
            engine.ingest(channel).status != cyptchat::EventStatus::Accepted)
            return 2;
        cyptchat::CyPSendProviderOptions fileOptions{.cacheDirectory = directory};
        fileOptions.resumeOnSourceChange = true;
        fileOptions.onProgress = [](const cyptchat::AttachmentTransferProgress&) {};
        cyptchat::CyPSendProvider provider(engine, fileOptions);
        const auto file = directory / "source.txt";
        {
            std::ofstream output(file);
            output << "installed source discovery module";
        }
        const auto ref = provider.publishFile("installed", "files", file, "text/plain");
        (void)engine.sendMessage("installed", "files", "file", {ref});
        provider.setSource(ref.id, engine.peerId());
        provider.clearSource(ref.id);
        unsigned callbacks = 0;
        provider.download(ref, [&](auto result) {
            ++callbacks;
            status = result.success ? 0 : 3;
        });
        if (!provider.pump().empty() || callbacks != 1)
            status = 4;
        unsigned suspended = 0;
        provider.download(ref, [&](auto result) {
            if (!result.success)
                ++suspended;
        });
        provider.pause(ref.id);
        provider.shutdown();
        unsigned resumed = 0, manuallyResumed = 0;
        fileOptions.onAutomaticResume = [&](const auto&, auto result) {
            if (result.success)
                ++resumed;
        };
        cyptchat::CyPSendProvider restored(engine, fileOptions);
        const auto saved = restored.resumableDownloads();
        if (suspended != 1 || saved.size() != 1 || !saved.front().paused || !saved.front().persistent)
            status = 7;
        else {
            restored.pauseDownload(saved.front().operationId);
            if (!restored.pump().empty() || resumed != 0 || restored.resumableDownloads().size() != 1)
                status = 8;
            restored.resumeDownload(saved.front().operationId, [&](auto result) {
                if (result.success)
                    ++manuallyResumed;
            });
            if (!restored.pump().empty() || manuallyResumed != 1 || !restored.resumableDownloads().empty())
                status = 9;
        }
        // The automatic controller remains enabled for jobs that were not manually paused.
        restored.download(ref, [](auto) {});
        restored.shutdown();
        cyptchat::CyPSendProvider automatic(engine, fileOptions);
        if (!automatic.pump().empty() || resumed != 1 || !automatic.resumableDownloads().empty())
            status = 10;
        automatic.shutdown();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        status = 5;
    }
    // Only the generated direct child of the explicit test workspace is owned by this consumer.
    const auto resolved = std::filesystem::weakly_canonical(directory);
    if (resolved.parent_path() == parent && resolved.filename().string().starts_with("cyptchat-consumer-")) {
        std::error_code ec;
        std::filesystem::remove_all(resolved, ec);
    }
    return status;
}
