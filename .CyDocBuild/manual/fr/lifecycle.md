---
id: lifecycle
title: Cycle de vie et stockage local
description: Gérer les workers, transmettre les callbacks et arrêter les fournisseurs sans concurrence entre écrivains.
section: Exploitation
order: 90
sourceRevision: 2
previous: bridge
next: troubleshooting
---

## Propriété des workers et callbacks {#threads}

La bibliothèque n’impose aucune boucle applicative. Exécutez les `pump()` Sync/Attachments/RTC depuis des workers de l’hôte, jamais depuis les callbacks du transport. Traitez les diagnostics renvoyés. Hashage/recherche du cache et SQLite peuvent occuper ce worker ; séparez-le du rendu UI.

Les appels Engine sont sûrs entre threads. Ses observateurs s’exécutent après commit sans son verrou d’écriture et peuvent rappeler Engine. Les notifications de façade s’exécutent sur le thread appelant/pump. Les callbacks de trames RTC peuvent provenir des threads du backend et doivent rester brefs ; mettez le décodage/rendu en file. Se désabonner ne rappelle pas un callback déjà copié pour distribution : conservez les objets capturés jusqu’à la fin des distributions en cours.

## Ordre d’arrêt {#shutdown}

1. Arrêtez et joignez les workers applicatifs exécutant pump.
2. Désabonnez les observateurs UI et arrêtez les traitements qui en dépendent.
3. Appelez les `shutdown()` des pièces jointes/RTC tant qu’Engine et backends existent.
4. Détruisez façade/synchroniseurs/adaptateurs avant Engine et backends réseau.

Ne détruisez pas un adaptateur depuis ses callbacks de transport. L’arrêt des pièces jointes attend les workers natifs ; les opérations persistantes autorisées inachevées survivent et leurs anciens callbacks se terminent une seule fois. Une exécution en pause a déjà terminé son invocation et ne conserve que métadonnées/blocs. La reprise enregistre toujours un callback pour la nouvelle vie applicative.

## Propriété du stockage {#storage}

Conservez la base Engine, ses WAL/SHM, la graine d’appareil, les clés et caches dans un stockage privé de l’application. Sauvegardez l’état durable de l’autorité de manière cohérente et n’exécutez jamais simultanément des autorités restaurées divergentes. La réplication par segments ne partage que ceux-ci, avec un écrivain physique par espace d’identité.

Un cache est lié à une identité et appartient exclusivement à un fournisseur actif. Son verrou OS est libéré à l’arrêt ou à la fin du processus. La récupération exige les mêmes identité, racines de confiance, historique Engine et clés. La bibliothèque vérifie les blocs réutilisables mais ne chiffre pas les objets complets au repos et ne les évince pas automatiquement. Définissez une politique disque/espace disponible et des caches distincts pour les applications/identités indépendantes.
