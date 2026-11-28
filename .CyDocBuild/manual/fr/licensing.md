---
id: licensing
title: Licences et distribution
description: Conserver les notices de la bibliothèque et des composants optionnels dans votre distribution.
section: Référence
order: 130
sourceRevision: 2
previous: api
next: ""
---

## Bibliothèque et composants {#components}

Le code original de CyPTChat est sous MIT, copyright 2026 Cyberalien. Conservez sa LICENSE complète avec les sources/binaires redistribués. L’application qui l’utilise choisit sa propre licence sous réserve des conditions de tous les composants incorporés.

| Composant | Licence | Périmètre |
| --- | --- | --- |
| SQLite 3.54.1 | Domaine public / blessing | Persistance embarquée |
| Monocypher 4.0.2 | BSD-2-Clause OR CC0-1.0 | Cryptographie embarquée |
| nlohmann/json 3.11.3 | MIT | Sérialisation embarquée |
| MD4C 0.5.2 | MIT | Analyseur Markdown embarqué |
| CyTransport | MIT | Réseau optionnel |
| CyPSend Core/Blake3 | MIT avec sa notice BLAKE3 | Transferts optionnels |
| CyRTC Core | MIT | Sessions temps réel optionnelles |
| CyDoc 0.2.0, PrismJS, Marked | MIT | Ce manuel local uniquement |

## Éléments à distribuer {#distribution}

Conservez les notices complètes de `third_party/licenses` et celles installées par les paquets CyLink choisis, y compris les backends/codecs supplémentaires activés par votre application. CMake installe les notices de la bibliothèque dans `share/CyPTChat` ; les paquets optionnels fournissent leurs propres notices et exports. Le manifeste source identifie les versions embarquées fixées.

Si vous distribuez ce manuel, copiez `Documentation.html`, `DocAI.md` et le dossier `DocData` complet, y compris `DocData/notices` et les notices des bundles générés. Le manuel n’ajoute aucune dépendance d’exécution C++ et n’exige pas Node.js chez le lecteur. Son espace de génération n’appartient pas au manuel installé.
