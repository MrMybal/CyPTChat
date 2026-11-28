<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/fr/overview">Manuel</a><br>
      <a href="https://github.com/MrMybal/CyPTChat">Dépôt</a><br><br>
      <sub>README</sub><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle"><strong>CyPTChat</strong><br><sub>Messagerie collaborative C++20</sub></td>
    <td width="300" align="right" valign="top">
      <p><sub>Licence de la bibliothèque</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.fr.md"><strong>0.1.0</strong></a><br><strong>EN DÉVELOPPEMENT</strong></p>
    </td>
  </tr>
</table>

<h1 align="center">CyPTChat</h1>

Bibliothèque C++20 modulaire de messagerie collaborative pour CyLink : événements signés, rôles délégués, salons privés chiffrés, SQLite WAL, réplication P2P/dossier partagé et adaptateurs CyPSend/CyRTC concrets.

> **EN DÉVELOPPEMENT · 0.1.0**
>
> Bibliothèque source en développement. Lire le [contrat de sécurité et les limites actuelles](VERSION.fr.md) avant intégration.

## À propos de CyPTChat

L’application choisit son UI, son réseau, ses périphériques, son keystore et ses threads. CyPTChat fournit le moteur, les droits, le stockage, la synchronisation, les transferts réels et les sessions RTC. Aucun framework graphique, boucle applicative ou périphérique n’est imposé.

Les trois modules principaux restent `Core`, `Sync` et `FrontendBridge`. Deux adaptateurs optionnels, `Attachments` et `RTC`, se branchent sur les bibliothèques CyLink existantes. Core et la façade UI compilent sans aucune bibliothèque réseau ou média. Les symboles C embarqués sont préfixés pour cohabiter avec les dépendances de l’application.

## Fonctionnalités

- **Événements :** signatures Ed25519, HLC pour l’affichage, création/édition/suppression/réactions et tombstones définitifs.
- **RBAC certifié :** décision signée par le propriétaire de la guilde, révision de contrôle chaînée et ordre persistant. Antidater un message ne permet plus de récupérer des droits révoqués. Hors ligne, une proposition attend sa confirmation.
- **Salons privés :** corps XChaCha20-Poly1305, clés scellées par destinataire, rotation et redistribution automatiques après retrait de droits de lecture.
- **Synchronisation :** CyTransport réel, vecteurs avec trous, réconciliation sur métadonnées indexées, priorités, réparation de la fin du journal après saturation et reconnexion optionnelle.
- **Dossier partagé :** segments groupés par écrivain, propositions et reçus de l’autorité, contrôles d’intégrité et reprise après écriture interrompue.
- **Fichiers et appels :** transferts CyPSend réels avec découverte des sources autorisées, basculement automatique, reprise des blocs vérifiés entre sources et après redémarrage, pause/reprise manuelles avec pause persistante, relance automatique après synchronisation récente des droits et disponibilité d’une source, relais des copies vérifiées et vérification BLAKE3 ; sessions CyRTC réelles, pistes voix/caméra/écran séparées et contrôle des révocations.
- **Façade :** callbacks réactifs, JSON-RPC groupé, pagination stable `(HLC, messageId)`, pièces jointes indexées et AST CommonMark/GFM avec mentions.

---

## Installation

CMake 3.24+ et un compilateur C++20 sont requis. Avec les dépendances installées dans `CMAKE_PREFIX_PATH` :

```cmake
find_package(CyPTChat 0.1 CONFIG REQUIRED COMPONENTS Core FrontendBridge)
target_link_libraries(MyApp PRIVATE CyPTChat::Core CyPTChat::FrontendBridge)
```

Cette configuration UI locale ne charge pas CyTransport/CyPSend/CyRTC. Ajouter les composants `Sync`, `Attachments` et/ou `RTC` selon les besoins. `CyPTChat::CyPTChat` agrège les composants demandés/disponibles.

Ouvrir [Documentation/Documentation.html](Documentation/Documentation.html#/fr/overview) depuis les sources locales pour le manuel anglais/français avec recherche. Conserver son dossier `DocData` complet à côté. La lecture ne nécessite ni Node.js ni serveur web.

Commencer par la [prise en main Core seule](Documentation/Documentation.html#/fr/quickstart), poursuivre avec le [tutoriel à deux pairs](Documentation/Documentation.html#/fr/tutorial), ou consulter la [résolution de problèmes](Documentation/Documentation.html#/fr/troubleshooting) pour une intégration existante. Le lecteur CyDoc 0.2.0 propose des liens précédent/suivant guidés, une recherche par section et des schémas accessibles des modules, autorisations et reprises.

## Sources, compilation et bibliothèques nécessaires

```sh
git clone https://github.com/MrMybal/CyPTChat.git
cd CyPTChat
```

Pour la compilation complète par défaut, fournir les sources voisines de [CyTransport](https://github.com/MrMybal/CyTransport), [CyPSend](https://github.com/MrMybal/CyPSend) et [CyRTC](https://github.com/MrMybal/CyRTC), ou leurs paquets CMake installés. Python 3 est utilisé par les outils de vérification des sources.

```sh
cmake -S . -B build/release -G "Visual Studio 17 2022" -A x64
cmake --build build/release --config Release
ctest --test-dir build/release -C Release --output-on-failure
cmake --install build/release --config Release --prefix build/install
```

La configuration ne télécharge rien. Une cible fournie par le parent est réutilisée ; sinon les chemins `CYPTCHAT_CYTRANSPORT_SOURCE_DIR`, `CYPTCHAT_CYPSEND_SOURCE_DIR` et `CYPTCHAT_CYRTC_SOURCE_DIR` sont examinés, puis `find_package(... CONFIG REQUIRED)` prend le relais. Les valeurs par défaut désignent les dossiers voisins `CyTransport`, `CyPSend` et `CyRTC`, indépendamment de l’emplacement des sources.

| Option | Défaut | Module |
| --- | --- | --- |
| `CYPTCHAT_BUILD_SYNC` | ON | Réseau et segments |
| `CYPTCHAT_BUILD_FRONTEND_BRIDGE` | ON | UI, dépend uniquement de Core |
| `CYPTCHAT_BUILD_ATTACHMENTS` | ON | Fournisseur CyPSend Core/Blake3 |
| `CYPTCHAT_BUILD_RTC` | ON | Fournisseur CyRTC Core |
| `CYPTCHAT_WITH_CYLINK_MEDIA` | ON | Défaut des deux options d’adaptateurs |
| `CYPTCHAT_BUILD_TESTS`, `CYPTCHAT_BUILD_EXAMPLES` | Projet autonome ON | Tests et démonstration |
| `CYPTCHAT_INSTALL` | ON | Installation et exports par composant |
| `CYPTCHAT_INSTALL_DOCUMENTATION` | ON | Manuel local dans `share/CyPTChat/Documentation` |
| `CYPTCHAT_WARNINGS_AS_ERRORS` | OFF | Diagnostics stricts pour les sources de la bibliothèque |

Désactiver Sync, FrontendBridge, Attachments et RTC pour Core seul. Pour une UI locale, conserver seulement FrontendBridge. Le [guide d’intégration](docs/Integration.md) fournit les configurations, les contrats de durée de vie et les exemples d’adaptateurs.

`tools\build.cmd` compile et teste avec MSVC/Ninja ; `tools\build-clang.cmd` utilise clang-cl. Windows x64 est testé avec ces deux compilateurs. Android ARM64 est compilé en croisé ; l’exécution sur appareil et l’exécution native Linux/macOS restent à valider sur leurs cibles.

## Sécurité et intégration hôte

Chaque pair fixe la clé publique du propriétaire de la guilde. Son moteur ordonne et signe les décisions ; les autres pairs lui transmettent leurs propositions par réseau, segments ou callback d’autorisation. La topologie peut rester entièrement P2P, sans processus serveur obligatoire. La confirmation requiert toutefois l’autorité logique de la guilde ; ses propositions restent en attente pendant son indisponibilité.

`CyPSendProvider` effectue les transferts et vérifie les fichiers reçus. `CyRtcProvider` négocie les sessions et transporte les trames ; les périphériques et codecs restent choisis par l’application. Le callback `configureSession` permet de raccorder les pipelines Audio/Video de CyRTC. Appeler les méthodes `pump()` depuis un worker géré par l’application.

---

## Licence

CyPTChat est sous licence [MIT](LICENSE). Conserver les [notices tierces complètes](third_party/licenses) et celles des paquets optionnels distribués.

| Bibliothèque · sources | Licence · texte | Utilisation / périmètre |
| --- | --- | --- |
| [SQLite 3.54.1](https://sqlite.org/) | [Domaine public](third_party/licenses/sqlite.txt) | Persistance Core ; embarqué |
| [Monocypher 4.0.2](https://monocypher.org/) | [BSD-2-Clause OR CC0-1.0](third_party/licenses/monocypher.md) | Signatures et chiffrement Core ; embarqué |
| [nlohmann/json 3.11.3](https://github.com/nlohmann/json) | [MIT](third_party/licenses/json.txt) | Sérialisation ; embarqué |
| [MD4C 0.5.2](https://github.com/mity/md4c) | [MIT](third_party/licenses/md4c.md) | Analyse Markdown ; embarqué |
| [CyTransport](https://github.com/MrMybal/CyTransport) | [MIT](third_party/licenses/CyTransport.txt) | Réseau optionnel, Attachments et RTC |
| [CyPSend](https://github.com/MrMybal/CyPSend) | [MIT](third_party/licenses/CyPSend.txt), avec sa notice BLAKE3 | Attachments Core/Blake3 optionnel |
| [CyRTC](https://github.com/MrMybal/CyRTC) | [MIT](third_party/licenses/CyRTC.txt) | RTC Core optionnel ; périphériques/codecs choisis par l’hôte |
| [CyDoc 0.2.0](https://github.com/MrMybal/CyDoc) | [MIT et notices du lecteur](Documentation/DocData/notices) | Manuel local uniquement ; aucune dépendance d’exécution C++ |

## Références et liens

- [Manuel anglais](Documentation/Documentation.html#/en/overview) · [Manuel français](Documentation/Documentation.html#/fr/overview)
- [Architecture](docs/Architecture.md)
- [Formats et sécurité du protocole](docs/Protocol.md)
- [Intégration](docs/Integration.md)
- [Licences](docs/Licensing.md)
- [Dépôt des sources](https://github.com/MrMybal/CyPTChat)
- [Suivi des problèmes](https://github.com/MrMybal/CyPTChat/issues)
