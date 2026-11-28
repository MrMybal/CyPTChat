---
id: authorization
title: Identité et autorisation
description: Conserver les identités, fixer les propriétaires et appliquer RBAC certifié et clés des salons privés.
section: Concepts
order: 30
sourceRevision: 2
previous: quickstart
next: sync
---


## Conserver et fixer les identités {#identity}

Stockez une graine persistante de 32 octets par appareil dans le keystore de l’hôte. Renseignez `EngineOptions::guildRoots` depuis une configuration de confiance ; n’acceptez pas une racine inconnue simplement parce qu’un événement initial distant la déclare. Le transport doit authentifier exactement la clé publique de l’Engine comme PeerId de 32 octets.

Chaque guilde possède une seule autorité logique de confiance. Son Engine ordonne et signe les reçus d’acceptation/refus avec un état durable à écrivain unique. N’exécutez pas de clones concurrents de sa base ou de sa graine. Une identité d’appareil appartient également à un seul écrivain.

## Actions en attente et acceptées {#decisions}

`sendMessage()` crée, signe et ingère un événement. Chez un pair non propriétaire, une autorité indisponible le laisse en attente ; il n’apparaît pas comme message accepté. Affichez cet état jusqu’à la notification de décision de l’Engine. HLC sert à l’affichage et aux diagnostics d’ordre, sans prouver une autorisation antérieure à une révocation.

TransportSync et FileSegmentSync échangent propositions et décisions signées. Vous pouvez aussi brancher `EngineOptions::authorize` sur un service de confiance renvoyant `owner.authorize(proposal)` ou `nullopt` pendant une indisponibilité. Engine vérifie toujours le reçu avec la racine fixée.

## Rôles et salons privés {#rights}

Les permissions combinent les rôles valides de la guilde et du salon. Une délégation demande `MANAGE_ROLES`, ne peut dépasser les droits de son émetteur et perd sa validité si les droits en amont disparaissent. Les cycles et chaînes dépassant la profondeur bornée sont refusés. Le propriétaire dispose de tous les droits.

Les corps des messages privés utilisent XChaCha20-Poly1305, avec partage de clés scellées pour chaque destinataire. La perte du droit de lecture déclenche chez le propriétaire une rotation d’époque et une distribution aux lecteurs restants. Les textes et anciennes clés déjà divulgués ne peuvent être rappelés. Les métadonnées comme les auteurs et dates restent visibles aux participants des segments.

## Révocation pendant l’utilisation {#revocation}

Les adaptateurs vérifient les droits locaux certifiés et arrêtent/refusent les échanges interdits à réception des contrôles. Un pair déconnecté ne connaît pas instantanément les révocations distantes. Les téléchargements sauvegardés automatiques utilisent une frontière récente de l’autorité ou une barrière de synchronisation fournie par l’hôte ; les requêtes manuelles demandent une synchronisation préalable des contrôles. Consultez la [reprise des pièces jointes](doc:attachments#restart) et les [limites](doc:limits#authorization).

## D’une proposition au message visible {#decision-flow}

```diagram
{"type":"sequence","title":"Confirmation certifiée par le propriétaire","description":"L’UI peut afficher le travail en attente, mais l’historique confirmé exige la décision du propriétaire fixé. S’il est indisponible, la proposition reste en attente.","actors":[{"id":"client","label":"Engine client"},{"id":"owner","label":"Engine propriétaire"},{"id":"ui","label":"Interface applicative"}],"messages":[{"from":"client","to":"ui","label":"Proposition en attente"},{"from":"client","to":"owner","label":"Proposition signée"},{"from":"owner","to":"client","label":"Reçu d’acceptation ou refus","reply":true},{"from":"client","to":"ui","label":"Historique accepté ou rejet"}]}
```

Le reçu lie l’action à la frontière de contrôle certifiée. Un horodatage local ne le remplace pas. Suivez le [tutoriel à deux pairs](doc:tutorial#walkthrough) pour observer l’aller-retour, ou le [diagnostic des messages](doc:troubleshooting#messages) si la confirmation n’arrive pas.
