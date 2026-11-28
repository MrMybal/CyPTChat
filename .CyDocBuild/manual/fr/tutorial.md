---
id: tutorial
title: Tutoriel — connecter deux pairs
description: Suivre la proposition d’un second pair autorisé jusqu’à la décision du propriétaire et l’historique visible.
section: Guides
parent: sync
order: 50
sourceRevision: 1
previous: sync
next: attachments
---

## Prérequis {#prerequisites}

Partez de l’[exemple local](doc:quickstart). Gardez sa guilde `team` et son salon `general` sur `ownerEngine`, puis créez un `clientEngine` distinct avec son identité et sa base. Les deux fixent la clé publique du propriétaire pour `team`. Fournissez des backends et sessions CyTransport authentifiés dont les PeerIds correspondent aux Engines ; création du transport et adresses appartiennent à votre application. Les extraits ci-dessous utilisent ces objets de l’hôte, et non une nouvelle fabrique de transport CyPTChat.

## Autoriser, connecter et confirmer {#walkthrough}

```steps
{"items":[{"title":"Accorder un rôle au client","body":"Chez le propriétaire, créez le rôle de lecture/écriture et attribuez-le à `clientEngine.peerId()` avec le premier extrait.","result":"Le propriétaire a certifié un rôle permettant au client de lire et d’envoyer dans cette guilde.","troubleshooting":"Une identité correspondante n’accorde aucun droit à elle seule : il n’existe aucun rôle implicite pour tout le monde. Vérifiez rôle et attribution chez le propriétaire."},{"title":"Raccorder la synchronisation","body":"Construisez les deux synchroniseurs, raccordez les backends et enregistrez les sessions existantes. Exécutez pump sur les workers de l’hôte. Attendez les contrôles de guilde, salon et rôle chez le client avant l’envoi.","result":"Le client peut résoudre le salon et sa dernière frontière d’autorisation appliquée.","troubleshooting":"Consultez les diagnostics pump, les racines de confiance et les PeerIds authentifiés. Une connexion seule ne prouve pas la synchronisation des contrôles."},{"title":"Envoyer depuis le client","body":"Appelez `clientEngine.sendMessage()` comme ci-dessous. Affichez la proposition en attente jusqu’à réception du reçu du propriétaire.","result":"Pendant les pump, le propriétaire certifie la proposition et les deux historiques montrent le message accepté.","troubleshooting":"Si elle reste en attente, suivez les [contrôles d’autorisation](doc:troubleshooting#messages). Modifier HLC n’obtient pas une acceptation."},{"title":"Reconnecter après interruption","body":"Déconnectez le client, conservez son identité/base et reconnectez sa session authentifiée. Poursuivez pump pour réconcilier les enregistrements manquants autorisés.","result":"L’historique confirmé reste local et les nouvelles décisions arrivent sans recréer d’identité.","troubleshooting":"Ne clonez pas la graine ou la base SQLite du propriétaire pour créer une seconde autorité. Rouvrez le stockage propre à chaque appareil."}]}
```

```cpp
const auto grant = [&](EventPayload payload) {
    return ownerEngine.ingest(ownerEngine.create("team", std::move(payload)));
};
(void)grant(RoleUpsert{{"writer", "team", "Writer", {},
    permissions::VIEW_CHANNEL | permissions::SEND_MESSAGES}});
(void)grant(MemberRoleAssign{clientEngine.peerId(), "writer", true});
```

```cpp
TransportSync ownerSync(ownerEngine, {BackfillPolicy::RecentDays, 7});
TransportSync clientSync(clientEngine, {BackfillPolicy::RecentDays, 7});
ownerSync.attach(ownerBackend);
clientSync.attach(clientBackend);
ownerSync.connect(ownerSession);
clientSync.connect(clientSession);
// Répéter sur le worker de l'hôte ; traiter chaque diagnostic renvoyé.
auto ownerErrors = ownerSync.pump();
auto clientErrors = clientSync.pump();
// Après synchronisation du salon et des contrôles de permissions chez le client :
auto proposal = clientEngine.sendMessage("team", "general", "Hello from the second peer");
```

## Observer le résultat {#observe}

Abonnez-vous aux notifications Engine ou interrogez `historyPage("general", HistoryCursor{}, 10)` après arrivée du reçu du propriétaire. Affichez la proposition en attente séparément de l’historique accepté. Pour ajouter un fichier, accordez aussi `ATTACH_FILES`, publiez puis envoyez sa référence signée et utilisez le [fournisseur de pièces jointes](doc:attachments#download). Pour les appels, créez un salon vocal et accordez les [droits RTC](doc:rtc#rooms) nécessaires.
