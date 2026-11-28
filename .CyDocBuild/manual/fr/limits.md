---
id: limits
title: Limites de fonctionnement
description: Comprendre disponibilité de l’autorité, bornes de reprise, topologie RTC et responsabilités de l’hôte.
section: Référence
order: 110
sourceRevision: 2
previous: troubleshooting
next: api
---

## Autorisation et disponibilité {#authorization}

Chaque guilde possède une seule autorité logique de confiance, sans consensus entre autorités concurrentes ni basculement automatique d’autorité. Les actions hors ligne attendent sa décision comme propositions. Une racine compromise peut accorder des droits ; protégez son keystore. Les révocations s’appliquent à réception des contrôles certifiés ; leur livraison immédiate est impossible à une partition inaccessible. Les textes/clés déjà divulgués ne peuvent être rappelés. Les demandes manuelles de fichiers utilisent le dernier état local certifié : synchronisez les contrôles avant de les émettre.

## Fichiers et récupération {#files}

La découverte concerne les pairs connectés authentifiés. Ouverture des connexions Internet, découverte d’adresses et authentification du backend appartiennent à l’hôte ; aucun DHT, index central des sources ou téléchargement simultané depuis plusieurs sources n’est fourni. Seuls les blocs complets revérifiés sont repris ; les blocs incomplets, corrompus ou non sauvegardés peuvent devoir être retéléchargés.

Travail actif, tentatives de sources et opérations persistantes sont bornés par configuration, avec un maximum strict de 4 096 opérations persistantes. Un journal plein refuse les nouvelles opérations durables au lieu d’évincer les anciennes. Le cache des objets complets ne possède aucun quota/éviction automatique. Le hashage synchrone du fournisseur peut occuper son worker pour les gros fichiers. Un cache accepte un seul fournisseur/identité actif. Le schéma tenant compte de la pause empêche volontairement le retour à un binaire qui ignorerait cet état.

## Taille de l’historique et du RTC {#scale}

Métadonnées et stockage des événements acceptés augmentent avec l’historique conservé. Le démarrage valide les événements persistants et reconstruit les vues proportionnellement à cet historique ; l’absence de limite fixe ne signifie ni temps de démarrage constant ni capacité prouvée à grande échelle.

RTC fonctionne en maillage de pairs avec un salon vocal rejoint par fournisseur et aucun SFU. Bande passante et travail des sessions augmentent avec les participants. Les valeurs par défaut incluent de la vidéo brute ; choisissez capacités, codecs et périphériques adaptés aux cibles. Aucune implémentation de capture, codec ou UI n’est imposée dans Core.

## Contrat hôte et plateformes {#platforms}

L’hôte fournit identité/clés persistantes, racines fixées, backend authentifié, workers et distribution UI. Le RPC local est réservé aux entrées de confiance. Les caches exigent une protection disque privée. Le paquet source est en développement ; Windows x64 est l’environnement natif exercé. La compilation croisée Android ARM64 ne valide pas l’exécution sur appareil, et l’exécution native Linux/macOS reste à valider. Conditions Internet réelles, matériel média et audit cryptographique indépendant relèvent encore du déploiement.

Les changements des sources et signalements sont accessibles dans le [dépôt](https://github.com/MrMybal/CyPTChat) et le [suivi des problèmes](https://github.com/MrMybal/CyPTChat/issues). Ces contraintes ne prétendent pas que tous les bugs sont connus ou absents.
