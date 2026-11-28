---
id: attachments
title: Transferts de pièces jointes
description: Publier, découvrir, télécharger, suspendre et reprendre des fichiers autorisés avec CyPSend.
section: Guides
order: 60
sourceRevision: 2
previous: tutorial
next: rtc
---


## Publier et télécharger {#download}

Liez `CyPTChat::Attachments`. Créez un fournisseur par Engine/cache et raccordez le backend authentifié de l’hôte. Enregistrez les sessions existantes avec `addPeer()` ; `attach()` observe également les nouvelles sessions.

```cpp
CyPSendProviderOptions options{.cacheDirectory = cacheDirectory};
options.onProgress = [](const AttachmentTransferProgress& p) {
    // Transmettre cet instantané à l'interface de progression de l'application.
};
auto files = std::make_shared<CyPSendProvider>(engine, options);
files->attach(backend);
files->addPeer(existingSession);
auto ref = files->publishFile(guildId, channelId, selectedFile, "image/png");
auto event = engine.sendMessage(guildId, channelId, "Photo", {ref});
// Chez un destinataire, après réception du message signé :
files->download(ref, [](TransferResult result) { /* traiter cette exécution */ });
auto errors = files->pump();
```

Le fournisseur copie les sources dans un cache immuable adressé par hash. Le destinataire exige le message signé autorisé d’origine, un manifeste à fichier unique correspondant, la taille et BLAKE3. Les offres non sollicitées sont rejetées. Un téléchargement complet vérifié peut être relayé aux autres lecteurs actuellement autorisés.

## Découverte et changement de source {#sources}

Aucune indication de source n’est obligatoire. Le fournisseur interroge les pairs connectés autorisés et bascule après refus, déconnexion, révocation de la source, expiration ou contenu invalide. `setSource(attachmentId, peerId)` privilégie la première source ; `clearSource()` retire cette préférence. Chaque tentative utilise un nouveau nonce ; une réponse tardive ne termine pas une autre tentative.

`resumeOnSourceChange=true` réutilise les blocs complets après fermeture des fichiers et sauvegarde de l’état natif par l’ancien écrivain. Le récepteur suivant revérifie les blocs annoncés avec son manifeste et demande les blocs manquants/corrompus. Un manifeste contradictoire fait abandonner ses données partielles. Les opérations indépendantes ne partagent jamais leur espace temporaire.

Les callbacks de progression s’exécutent hors du verrou du fournisseur depuis `pump()`. `operationId` reste stable entre tentatives/redémarrages ; `peerId` et `attempt` identifient la source actuelle. `completedBytes` inclut `resumedBytes` ; `wireBytes` compte les nouvelles données de blocs de cette tentative. Les compteurs sont propres à chaque tentative, non cumulés. Un fichier complet déjà en cache ne nécessite pas de notification de progression.

## Pause et reprise manuelles {#pause}

```cpp
files->pauseDownload(operationId); // Opération identifiée par la progression ou la liste sauvegardée.
files->pause(ref.id);              // Toutes les exécutions de cette pièce jointe, même en file.
// Plus tard, après synchronisation des permissions :
files->resumeDownload(operationId, [](TransferResult result) { /* nouvelle exécution */ });
```

La pause enregistre son intention avant d’arrêter le worker de réception, conserve les blocs et libère une place active. L’invocation courante se termine une seule fois depuis `pump()`/`shutdown()` avec `success=false` et `error="Download paused"`. Répéter une pause est sans effet supplémentaire. Chaque reprise reçoit un nouveau callback et attend l’ancien écrivain avant de réutiliser l’espace temporaire. La reprise manuelle conserve les blocs valides indépendamment de la politique de changement de source.

`resumableDownloads()` liste les opérations dormantes actuellement autorisées avec `operationId`, `location`, `paused` et `persistent`. Une opération en pause ne redémarre pas après reconnexion d’une source, synchronisation des contrôles ou simple `download(ref, callback)`. Seul `resumeDownload()` efface explicitement cet état après vérification des droits/référence et de la capacité. Un contrôle échoué la laisse en pause. `cancel(attachmentId)` supprime les opérations actives/sauvegardées et leurs données partielles après arrêt des écrivains.

## Récupération et démarrage automatique {#restart}

`resumeAfterRestart=true` enregistre un journal SQLite WAL/FULL lié à l’identité avant les écritures de réception. Rouvrez les mêmes historique Engine, identité d’appareil, racines fixées, clés et cache. Le journal ne contient aucun callback ni preuve d’autorité indépendante. Un historique ou des clés manquants reportent les opérations ; une révocation, une référence retirée ou une racine modifiée les invalide. Seuls les blocs sauvegardés et revérifiés sont réutilisés ; un arrêt brutal peut perdre le travail le plus récent non sauvegardé.

`automaticResume=true` permet à `pump()` de reprendre les opérations non suspendues après synchronisation des droits et réponse positive d’une source disponible, ou vérification d’un fichier local complet. Par défaut, une réponse authentifiée de l’autorité fixée doit correspondre à `Engine::authorizationHead(guild)`. L’observation dure `authorizationFreshness` (5 secondes par défaut), avec rafraîchissement à mi-parcours. Déconnexion, expiration ou nouvelle frontière suspendent les exécutions automatiques en conservant les blocs. Le fournisseur de l’autorité doit accepter les requêtes de frontière ; il peut ne posséder aucun fichier ni téléchargement automatique.

Pour une autre implémentation de synchronisation, fournissez le callback de confiance `authorizationSynchronized(guild)`. Renvoyez vrai uniquement après synchronisation authentifiée des contrôles ; connexion, historique chargé et délai écoulé ne suffisent pas. Le callback s’exécute hors verrou et n’est utilisé que si la frontière locale capturée reste inchangée. Aucune liaison avec le module Sync n’est requise.

Utilisez `onAutomaticResume(operationId, result)` pour les exécutions automatiques du nouveau processus. Une erreur récupérable termine une exécution une seule fois et la conserve pour un nouvel essai. L’arrêt normal termine de même les anciens callbacks actifs avec une erreur indiquant la sauvegarde pour redémarrage. Aucune fermeture de l’ancien processus n’est restaurée. Désactivez `automaticResume` pour planifier manuellement. Avec `resumeAfterRestart=false`, les pauses ne durent que pendant la vie du fournisseur (`persistent=false`) et expirent à son arrêt.

## Bornes et propriété du cache {#options}

| Option | Défaut | Signification |
| --- | --- | --- |
| `maximumConcurrentTransfers` | 16 | Travail actif ; une pause libère une place |
| `maximumDiscoveryPeers` | 32 | Maximum 256 pairs authentifiés par opération |
| `maximumSourceAttempts` | 8 | Au plus la limite de pairs de découverte |
| `discoveryTimeout` | 1 seconde | Délai de disponibilité / offre initiale |
| `requestTimeout` | 30 secondes | Inactivité, délai rafraîchi par la progression |
| `maximumResumableDownloads` | 1 024 | Opérations persistantes actives/dormantes ; maximum 4 096 |
| `automaticRetryMinimum/Maximum` | 1 / 30 secondes | Bornes du délai exponentiel entre essais |

Un seul fournisseur possède le cache sous verrou OS. Ne le partagez jamais entre identités ou fournisseurs actifs. Les anciens journaux migrent vers le schéma tenant compte de la pause ; les anciens binaires refusent son marqueur versionné. Aucun quota ni éviction automatique des objets complets n’est fourni. Protégez le cache selon la politique disque de l’application. Consultez les [limites](doc:limits#files).

## Comprendre les états de reprise {#recovery-flow}

```diagram
{"type":"flow","title":"Téléchargements sauvegardés et pause manuelle","description":"Le démarrage automatique ne considère que les opérations non suspendues. La reprise manuelle vérifie droits et capacité ; annulation ou révocation connue supprime l’opération.","nodes":[{"id":"saved","label":"Opération sauvegardée non suspendue","x":20,"y":20,"link":"doc:attachments#restart"},{"id":"gate","label":"Droits récents + source disponible","x":300,"y":20,"kind":"decision"},{"id":"active","label":"Téléchargement actif","x":600,"y":20},{"id":"paused","label":"Opération en pause + blocs conservés","x":600,"y":230,"link":"doc:attachments#pause"},{"id":"resume","label":"Reprise explicite + droits/capacité","x":300,"y":230},{"id":"removed","label":"Annulation / révocation connue : suppression","x":20,"y":370}],"edges":[{"from":"saved","to":"gate"},{"from":"gate","to":"active","label":"Prêt"},{"from":"active","to":"paused","label":"Pause"},{"from":"paused","to":"resume","label":"Reprise demandée"},{"from":"resume","to":"active","label":"Valide"},{"from":"paused","to":"removed"}]}
```

Une exécution automatique attendant les contrôles récents diffère d’une pause manuelle. Consultez l’indicateur sauvegardé `paused` avant de décider une reprise ; ni délai de nouvel essai ni nouvelle source ne l’efface. Le [diagnostic des téléchargements](doc:troubleshooting#downloads) donne les erreurs et actions correspondantes.
