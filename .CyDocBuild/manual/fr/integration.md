---
id: integration
title: Intégrer la bibliothèque
description: Choisir des composants CMake indépendants et créer un premier Engine.
section: Commencer
order: 10
sourceRevision: 2
previous: overview
next: quickstart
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

Pour un programme exécutable complet et son résultat attendu, poursuivez avec la [première conversation locale](doc:quickstart#run). Ajoutez le réseau seulement après ce premier contrôle Core seul.

## Explorer les dépendances des modules {#module-map}

Chaque composant optionnel CyPTChat utilise Core. FrontendBridge n’ajoute aucune dépendance réseau ; Sync, Attachments et RTC utilisent aussi CyTransport. Attachments utilise en plus CyPSend Core/Blake3, et RTC utilise CyRTC Core. Chaque nœud ouvre son guide d’intégration.

```graph
{"id":"module-dependencies-graph","title":"Dépendances des modules CyPTChat","controls":"minimal","nodes":[{"id":"core","title":"Core","description":"Événements signés, permissions, stockage et Markdown ; aucune dépendance réseau ou média.","x":660,"y":20,"inputs":[{"id":"used-by","label":"Utilisé par","type":"data"}],"link":"doc:api#core"},{"id":"bridge","title":"FrontendBridge","description":"Frontière UI native/WebView ; dépend uniquement de Core.","x":330,"y":20,"outputs":[{"id":"core","label":"Core","type":"data"}],"link":"doc:bridge"},{"id":"sync","title":"Sync","description":"Synchronisation réseau et par segments ; utilise Core et CyTransport.","x":330,"y":190,"outputs":[{"id":"core","label":"Core","type":"data"},{"id":"transport","label":"CyTransport","type":"data"}],"link":"doc:sync"},{"id":"attachments","title":"Attachments","description":"Transferts autorisés avec reprise ; utilise aussi CyPSend Core/Blake3.","x":330,"y":360,"outputs":[{"id":"core","label":"Core","type":"data"},{"id":"transport","label":"CyTransport","type":"data"}],"link":"doc:attachments"},{"id":"rtc","title":"RTC","description":"Sessions voix, caméra et écran ; utilise aussi CyRTC Core.","x":330,"y":530,"outputs":[{"id":"core","label":"Core","type":"data"},{"id":"transport","label":"CyTransport","type":"data"}],"link":"doc:rtc"},{"id":"transport","title":"CyTransport","description":"Réseau authentifié choisi par l’hôte ; adresses et durée de vie du backend appartiennent à l’application.","x":660,"y":360,"inputs":[{"id":"used-by","label":"Utilisé par","type":"data"}],"link":"doc:sync#network"}],"links":[{"from":["bridge","core"],"to":["core","used-by"]},{"from":["sync","core"],"to":["core","used-by"]},{"from":["attachments","core"],"to":["core","used-by"]},{"from":["rtc","core"],"to":["core","used-by"]},{"from":["sync","transport"],"to":["transport","used-by"]},{"from":["attachments","transport"],"to":["transport","used-by"]},{"from":["rtc","transport"],"to":["transport","used-by"]}]}
```

Le graphe s’ouvre en mode lecture. Choisissez **Explorer le graphe** pour déplacer/zoomer, ou développez **Vue textuelle : nœuds et connexions** pour chercher un module et suivre ses liens au clavier. Échap quitte l’exploration ; aucun plein écran natif n’est nécessaire.
