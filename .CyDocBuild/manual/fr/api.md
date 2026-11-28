---
id: api
title: Carte des API publiques
description: Trouver en-têtes publics, opérations, résultats et contrats des callbacks sans listings d’implémentation.
section: Référence
order: 120
sourceRevision: 2
previous: limits
next: licensing
---

## Core {#core}

Incluez `<CyPTChat/Core/Engine.hpp>` pour Engine, ou `<CyPTChat/CyPTChat.hpp>` pour les composants disponibles. Les API utilisent le namespace `cyptchat`. Les inclusions optionnelles de l’en-tête général suivent les définitions des composants CMake.

| Opération | Entrées et résultat | Contrat |
| --- | --- | --- |
| `Engine(Identity, EngineOptions)` | Identité, chemin de base et racines de confiance | Ouvre le stockage, vérifie l’historique et reconstruit les vues ; erreurs par exceptions |
| `create(guild, EventPayload)` | Guilde et contenu typé → `Event` | Réserve une séquence et signe ; sans ingestion/publication |
| `ingest(event)` | Événement signé → `IngestResult` | Vérifie et conserve l’état accepté/en attente/refusé |
| `authorize(event)` | Proposition → `AuthorityReceipt` | Disponible sur l’Engine propriétaire de la guilde |
| `sendMessage(guild, channel, markdown, attachments)` | Contenu → `Event` | Crée/signe/ingère ; peut rester en attente hors propriétaire |
| `editMessage(guild, channel, message, markdown, attachments)` | ID existant et nouveau contenu → `Event` | Suit le même parcours d’autorisation |
| `historyPage(channel, before, limit)` | `HistoryCursor`, 1..1000 → `HistoryPage` | Pagination stable de l’historique actuellement visible |
| `attachment(id)` | ID de référence → `AttachmentLocation` optionnel | Index des messages actuellement visibles |
| `authorizationHead(guild)` | Guilde → `AuthorizationHead` | Révision/ID du contrôle appliqué ; sans preuve de fraîcheur réseau |
| `subscribe(observer)` / `unsubscribe(token)` | Callback / jeton renvoyé | Notifications après commit sur le thread appelant |

Les en-têtes de modèles/événements définissent `AttachmentRef`, `AttachmentLocation`, `Event`, `IngestResult`, `HistoryCursor`, `Message` et les contenus typés tels que `GuildUpsert`, `ChannelUpsert`, `MsgCreate` et `MsgDelete`. Les déclarations et valeurs par défaut complètes se trouvent dans les en-têtes publics.

## Synchronisation et UI {#sync-ui}

`<CyPTChat/Sync/TransportSync.hpp>` expose `attach`, `connect`, `publish`, `requestHistoryPage`, `trackPeer`, `sendEphemeral` et `pump(budget)` renvoyant les diagnostics. `<CyPTChat/Sync/FileSegmentSync.hpp>` expose `exportLocal()` et `importSegments()` pour les segments.

`<CyPTChat/Bridge/FrontendBridge.hpp>` expose `dispatch(jsonRpc)` local, les notifications, les demandes de vues d’historique, la politique de pièces jointes et l’enregistrement de fournisseurs abstraits. `<CyPTChat/Bridge/Providers.hpp>` définit `IAttachmentTransferProvider` et `IVoiceVideoSessionProvider`, permettant un adaptateur personnalisé sans dépendances média concrètes.

## Pièces jointes {#files}

Incluez `<CyPTChat/Adapters/CyPSendProvider.hpp>` et liez Attachments. `publishFile(guild, channel, path, mime)` renvoie un `AttachmentRef`. `download(ref, completion)` lance/récupère une exécution. `pause(attachmentId)` suspend toutes les exécutions correspondantes ; `pauseDownload(operationId)` n’en suspend qu’une. `resumableDownloads()` renvoie les instantanés des opérations dormantes ; `resumeDownload(operationId, completion)` en reprend explicitement une. `cancel(attachmentId)` abandonne les opérations correspondantes. `pump(budget)` renvoie les diagnostics ; `shutdown()` attend les workers.

`TransferResult` contient `success`, `path` et `error`. La complétion est appelée une fois par invocation. La pause termine cette invocation en erreur et la reprise reçoit un nouveau callback. `AttachmentTransferProgress` contient les IDs pièce jointe/pair/opération, la tentative et les compteurs d’octets. Consultez le [contrat des transferts](doc:attachments#pause).

## RTC {#rtc}

Incluez `<CyPTChat/Adapters/CyRtcProvider.hpp>` et liez RTC. Les méthodes sont `attach`, `addPeer`, `join`, `leave`, `setCamera`, `setScreenShare`, `sendAudioFrame`, `sendVideoFrame`, `connectedSessions`, `pump` et `shutdown`. `RtcTrack` choisit Voice, Camera ou Screen. Configurez `onFrame`, `onState` et éventuellement `configureSession` dans `CyRtcProviderOptions`. Consultez [RTC](doc:rtc) pour les capacités et la propriété des threads.
