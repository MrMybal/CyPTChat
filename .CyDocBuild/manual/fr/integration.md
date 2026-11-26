---
id: integration
title: Intégrer la bibliothèque
description: Choisir des composants CMake indépendants et créer un premier Engine.
section: Guides
parent: overview
order: 10
sourceRevision: 1
---

## Choisir les modules {#modules}

| Composant / cible CMake | Dépendances | Rôle |
| --- | --- | --- |
| `CyPTChat::Core` | Bibliothèques C permissives embarquées, threads | Identité, événements, RBAC, stockage et Markdown |
| `CyPTChat::FrontendBridge` | Core | Événements UI et JSON-RPC local |
| `CyPTChat::Sync` | Core, CyTransport | Réplication réseau et par segments |
| `CyPTChat::Attachments` | Core, CyTransport, CyPSend Core/Blake3 | Transferts de fichiers autorisés |
| `CyPTChat::RTC` | Core, CyTransport, CyRTC Core | Salons et sessions média |

```cmake
find_package(CyPTChat 0.1 CONFIG REQUIRED COMPONENTS Core FrontendBridge)
target_link_libraries(MyApp PRIVATE CyPTChat::FrontendBridge)
```

Demandez explicitement les autres composants. `CyPTChat::CyPTChat` agrège les composants demandés/disponibles. Core et la façade ne nécessitent aucun paquet réseau ou média.

## Compiler et installer {#build}

Utilisez CMake 3.24+ et un compilateur C++20. Placez les sources de CyTransport, CyPSend et CyRTC à côté de CyPTChat, renseignez `CYPTCHAT_*_SOURCE_DIR`, fournissez les cibles parentes ou installez leurs paquets CMake dans `CMAKE_PREFIX_PATH`. La configuration ne télécharge aucune dépendance.

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --config Release --parallel 4
cmake --install build/release --config Release --prefix build/install
```

Pour Core seul, désactivez `CYPTCHAT_BUILD_SYNC`, `CYPTCHAT_BUILD_FRONTEND_BRIDGE`, `CYPTCHAT_BUILD_ATTACHMENTS` et `CYPTCHAT_BUILD_RTC`. Conservez uniquement FrontendBridge pour une UI locale. L’installation exporte en-têtes, archives, paquets par composant et notices. `CYPTCHAT_INSTALL_DOCUMENTATION` contrôle l’installation de ce manuel déjà généré ; sa génération reste indépendante de CMake.

## Créer un Engine propriétaire {#engine}

Cet exemple minimal en mémoire crée une identité et une guilde pour une exécution :

```cpp
#include <CyPTChat/CyPTChat.hpp>
using namespace cyptchat;
Identity device;
EngineOptions settings;
settings.guildRoots["team"] = device.publicKey();
Engine engine(std::move(device), settings);
(void)engine.ingest(engine.create("team", GuildUpsert{"Team"}));
(void)engine.ingest(engine.create("team", ChannelUpsert{{"general", "team", "General"}}));
auto message = engine.sendMessage("team", "general", "Hello");
```

Une application réelle doit conserver sa graine et renseigner `settings.database` avec un fichier persistant privé. Les autres pairs fixent indépendamment la clé publique de ce propriétaire et reçoivent l’historique certifié par synchronisation. Consultez l’[autorisation](doc:authorization#identity) avant de prolonger cet exemple.
