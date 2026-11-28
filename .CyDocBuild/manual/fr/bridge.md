---
id: bridge
title: Façade pour UI native et WebView
description: Raccorder JSON-RPC local, notifications, historique stable et politique de pièces jointes.
section: Guides
order: 80
sourceRevision: 2
previous: rtc
next: lifecycle
---

## Frontière locale de confiance {#boundary}

Liez `CyPTChat::FrontendBridge` ; sa seule dépendance est Core. Construisez `FrontendBridge(engine, optionalSyncProvider)`, inscrivez un observateur avec `subscribe()` et transmettez les événements au dispatcher UI de l’hôte. `dispatch()` fournit JSON-RPC 2.0 pour une frontière native/WebView locale de confiance, et non un serveur RPC réseau public. Les requêtes groupées, notifications et erreurs structurées sont gérées. Les clés brutes ne sont pas renvoyées par RPC.

```cpp
FrontendBridge bridge(engine);
auto subscription = bridge.subscribe([](const FrontendEvent& event) {
    // Transmettre event.method et event.json à l'UI.
});
auto reply = bridge.dispatch(R"({"jsonrpc":"2.0","id":1,"method":"channels.list","params":{"guildId":"team"}})");
// Avant de libérer les objets capturés par l'observateur :
bridge.unsubscribe(subscription);
```

## Actions et fournisseurs {#methods}

Les méthodes couvrent mises à jour guilde/salon/rôle, attribution de rôles, envoi/édition/suppression/réactions des messages, historique, liste des salons, téléchargements, voix/caméra/écran et états éphémères. `history.request` utilise les curseurs HLC/ID de message stables. L’hôte affiche les propositions en attente séparément des messages confirmés.

Raccordez les implémentations par `setAttachmentProvider()` et `setVoiceVideoProvider()`. La façade accepte des interfaces abstraites ; une implémentation personnalisée n’exige pas les cibles concrètes CyPSend/CyRTC. Les API de pause/reprise appartiennent au fournisseur Attachments concret et sont appelées directement par l’hôte ; ce ne sont pas de nouvelles méthodes JSON-RPC.

## Rendu et images automatiques {#rendering}

Markdown est un AST CommonMark/GFM avec mentions de chat. Le HTML brut reste du texte et les schémas d’URL dangereux sont retirés. Le rendu doit néanmoins échapper textes/attributs et décider de la résolution des liens/mentions. N’utilisez pas une entrée RPC locale ou le HTML rendu comme mécanisme d’authentification réseau.

`AttachmentPolicy` télécharge par défaut les images de moins de 5 Mio. Une politique de salon prime sur celle de l’utilisateur ; zéro désactive les images automatiques. La recherche manuelle utilise l’index Engine plutôt que la vue courante. Un téléchargement concret en pause le reste même si un parcours UI rappelle le téléchargement ordinaire.
