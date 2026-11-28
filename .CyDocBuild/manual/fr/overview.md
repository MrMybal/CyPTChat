---
id: overview
title: CyPTChat
description: Intégrer une messagerie modulaire, des transferts autorisés et des sessions RTC dans une application C++20.
section: Commencer
order: 0
sourceRevision: 2
previous: ""
next: integration
---


## Commencer {#getting-started}

CyPTChat 0.1.0 est une bibliothèque en développement pour les applications natives, services et WebViews. Elle fournit les événements signés de guildes et de salons, les permissions certifiées par rôles, les messages privés chiffrés, le stockage SQLite, la synchronisation et les adaptateurs optionnels CyPSend/CyRTC. Votre application gère son interface, son backend réseau, ses périphériques, son stockage d’identités et ses workers.

1. Choisissez les [modules](doc:integration#modules) nécessaires à votre application.
2. Conservez une identité par appareil et fixez l’[autorité de la guilde](doc:authorization#identity).
3. Créez un Engine, puis raccordez la synchronisation et les fournisseurs optionnels.
4. Exécutez les fournisseurs sur votre worker et transmettez les notifications à l’UI.

## Trouver une procédure {#topics}

| Besoin | Guide |
| --- | --- |
| Compiler ou utiliser certains composants | [Intégration](doc:integration) |
| Comprendre les propositions en attente, les rôles et les clés privées | [Identité et autorisation](doc:authorization) |
| Synchroniser par backend ou dossier partagé | [Synchronisation](doc:sync) |
| Télécharger, mettre en pause et reprendre des fichiers | [Pièces jointes](doc:attachments) |
| Raccorder les pistes voix, caméra et écran | [RTC](doc:rtc) |
| Brancher une UI native ou une WebView | [Façade UI](doc:bridge) |
| Trouver les points d’entrée publics | [Carte des API](doc:api) |
| Gérer workers, arrêt et stockage local | [Cycle de vie](doc:lifecycle) |

Consultez les [limites de fonctionnement](doc:limits) et les [licences](doc:licensing) avant distribution. Ce manuel s’ouvre directement depuis les fichiers locaux : gardez `Documentation.html` avec son dossier `DocData` complet. Recherche, navigation et changement de langue fonctionnent sans serveur web.

## Choisir un parcours {#reading-paths}

- **Première intégration :** [choisir les modules](doc:integration#modules) → [exécuter une conversation locale](doc:quickstart) → [comprendre identité et décisions](doc:authorization) → [connecter deux pairs](doc:tutorial).
- **Ajouter une capacité :** ouvrez les [pièces jointes](doc:attachments), [RTC](doc:rtc) ou la [façade UI](doc:bridge). Chaque guide précise sa cible optionnelle et les objets fournis par l’hôte.
- **Une intégration fonctionne mal :** commencez par la [résolution de problèmes](doc:troubleshooting), puis les [règles de cycle de vie](doc:lifecycle) et les [limites](doc:limits).

Utilisez les liens précédent/suivant pour suivre le parcours d’intégration sans chercher dans l’arbre. Les résultats de recherche indiquent leur rubrique et peuvent ouvrir directement la section correspondante. Effacez les filtres si une requête semble vide. Les schémas possèdent une explication textuelle et un agrandissement dans la fenêtre ; le graphe des modules conserve le défilement ordinaire jusqu’au choix **Explorer le graphe**.
