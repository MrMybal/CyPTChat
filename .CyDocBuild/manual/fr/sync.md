---
id: sync
title: Synchronisation
description: Échanger propositions, décisions et historique avec CyTransport ou des segments à écrivain unique.
section: Guides
order: 40
sourceRevision: 2
previous: authorization
next: tutorial
---

## Réplication réseau {#network}

Créez TransportSync avant les actions locales à publier immédiatement. Raccordez le backend de l’hôte et connectez des sessions authentifiées dont les PeerIds correspondent aux identités Engine :

```cpp
TransportSync sync(engine, {BackfillPolicy::RecentDays, 7});
sync.attach(backend);
sync.connect(authenticatedSession);
auto errors = sync.pump(64);
```

Les objets backend/session proviennent de votre intégration CyTransport. Appelez régulièrement `pump()` depuis un worker applicatif et traitez ses diagnostics. Les callbacks du backend mettent les entrées en file ; ils n’exécutent pas le travail de base de données. `trackPeer()` active les reconnexions avec les adresses fournies par l’hôte. Il ne découvre pas les points d’accès Internet.

## Demander l’historique {#history}

`requestHistoryPage(channelId, HistoryCursor{}, limit)` demande une page de la vue ; la limite acceptée est 1..1000. Utilisez le curseur stable `(HLC, messageId)` renvoyé pour ne pas sauter des messages de même date. `BackfillPolicy::None` omet l’ancien historique distant tout en conservant la réconciliation des événements récents et les décisions concernant les propositions de l’auteur. Les contrôles de permissions actuels restent nécessaires.

Les vecteurs avec trous et les métadonnées indexées réconcilient les enregistrements autorisés manquants. Les priorités temps réel/vue/arrière-plan et les files bornées évitent un tampon de transmission sans limite. `publish()` reste disponible, mais les changements ordinaires de l’Engine sont publiés automatiquement.

## Dossiers partagés {#segments}

```cpp
FileSegmentSync segments(engine, {.directory = segmentDirectory});
auto exported = segments.exportLocal();
auto imported = segments.importSegments();
```

Regroupez les exports après les changements et importez après les notifications ou scans du dossier. Seul l’écrivain physique correspondant ajoute des données à son espace de segments. Ceux-ci contiennent propositions d’auteurs et reçus du propriétaire avec contrôles de signatures et de sommes de contrôle ; une fin interrompue est reprise à l’import/export suivant. Gardez SQLite/WAL, graines et caches de fichiers hors du dossier partagé. Ne synchronisez pas la base elle-même. Consultez le [cycle de vie des écrivains](doc:lifecycle#storage).
