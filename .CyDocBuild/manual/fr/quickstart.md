---
id: quickstart
title: Première conversation locale
description: Exécuter un petit exemple Core seul avant d’ajouter le transport ou les médias.
section: Commencer
parent: integration
order: 20
sourceRevision: 1
previous: integration
next: authorization
---

## Ce que vous allez créer {#goal}

Créez une identité propriétaire temporaire, une guilde et un salon texte, puis envoyez et relisez un message confirmé. Ce tutoriel utilise seulement `CyPTChat::Core` ; il ne demande ni backend réseau, ni service d’autorité, ni périphérique média. Il permet de vérifier l’intégration de base avant le [tutoriel à deux pairs](doc:tutorial).

## Exécuter l’exemple {#run}

```steps
{"items":[{"title":"Lier Core","body":"Ajoutez la configuration CMake ci-dessous à une petite application utilisant votre paquet CyPTChat installé.","result":"CMake ne résout que Core et ses dépendances embarquées.","troubleshooting":"Si le paquet est introuvable, installez d’abord CyPTChat et renseignez son préfixe dans `CMAKE_PREFIX_PATH`. Consultez [compiler et installer](doc:integration#build)."},{"title":"Créer le propriétaire et le salon","body":"Enregistrez le programme C++ ci-dessous dans `main.cpp`. La nouvelle identité est le propriétaire fixé de cette guilde temporaire.","result":"Les événements de guilde et de salon sont acceptés immédiatement par leur propriétaire.","troubleshooting":"N’utilisez pas la clé d’un autre pair comme propriétaire en attendant une confirmation locale. Consultez les [actions en attente](doc:authorization#decisions)."},{"title":"Envoyer et relire","body":"Compilez et exécutez le programme. Il vérifie le message obtenu depuis l’index local d’historique.","result":"Le programme affiche `Hello from CyPTChat` et renvoie zéro.","troubleshooting":"Un historique vide indique une séquence de création/salon/envoi non acceptée ou des droits de lecture absents. Suivez le [diagnostic des messages](doc:troubleshooting#messages)."}]}
```

```cmake
cmake_minimum_required(VERSION 3.24)
project(ChatQuickstart LANGUAGES CXX)
find_package(CyPTChat 0.1 CONFIG REQUIRED COMPONENTS Core)
add_executable(chat-quickstart main.cpp)
target_link_libraries(chat-quickstart PRIVATE CyPTChat::Core)
```

```cpp
#include <CyPTChat/Core/Engine.hpp>
#include <iostream>

int main() {
    using namespace cyptchat;
    Identity device;
    EngineOptions options;
    options.guildRoots["team"] = device.publicKey();
    Engine engine(std::move(device), options);
    const auto accept = [&](EventPayload payload) {
        return engine.ingest(engine.create("team", std::move(payload))).status == EventStatus::Accepted;
    };
    if (!accept(GuildUpsert{"Team"}) ||
        !accept(ChannelUpsert{{"general", "team", "General"}}))
        return 1;
    (void)engine.sendMessage("team", "general", "Hello from CyPTChat");
    const auto page = engine.historyPage("general", HistoryCursor{}, 10);
    if (page.messages.size() != 1 || page.messages.front().markdown != "Hello from CyPTChat")
        return 2;
    std::cout << page.messages.front().markdown << '\n';
}
```

## Passer aux données persistantes {#persistent}

Cet exemple crée volontairement une identité neuve et une base en mémoire à chaque exécution. Dans une application réelle, sauvegardez/chargez la graine via le keystore, conservez les mêmes racines de confiance indépendantes et renseignez `EngineOptions::database` avec un fichier privé. Ne placez jamais cette base ou graine dans un dossier partagé de segments. Lisez la [propriété des identités](doc:authorization#identity) et le [cycle du stockage](doc:lifecycle#storage) avant d’ajouter des pairs.
