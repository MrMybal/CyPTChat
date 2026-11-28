---
id: troubleshooting
title: Résolution de problèmes
description: Diagnostiquer messages absents, téléchargements en attente ou en pause, sessions RTC et ressources d’aide locale.
section: Exploitation
order: 100
sourceRevision: 1
previous: lifecycle
next: limits
---

## Commencer par les diagnostics {#diagnostics}

Traitez chaque diagnostic renvoyé par `pump()` et chaque erreur de `TransferResult`. Notez l’ID d’opération et distinguez proposition en attente, transfert suspendu et exécution terminée en échec. Gardez clés d’appareil, corps des messages et identifiants d’authentification hors des rapports. Ne désactivez pas signatures ou permissions pour faire disparaître une erreur.

## Message en attente ou absent {#messages}

1. Confirmez que les pairs fixent la même clé propriétaire de confiance indépendante et utilisent des identités persistantes distinctes.
2. Vérifiez la certification du salon, du rôle et de son attribution par le propriétaire. Aucun rôle implicite n’accorde de droits à tout le monde.
3. Exécutez la synchronisation jusqu’à application des contrôles côté client ; vérifiez ensuite réception de la proposition par l’autorité et retour de son reçu.
4. Consultez `IngestResult` et les décisions du propriétaire. Une proposition en attente n’est pas une entrée d’historique acceptée. Modifier HLC ne rétablit aucun droit.

Si un message privé est verrouillé, synchronisez son époque et son partage de clé autorisé. Ne réutilisez pas une ancienne époque après révocation du droit de lecture. Consultez les [salons privés](doc:authorization#rights).

## Téléchargement en attente, en pause ou impossible à reprendre {#downloads}

| Symptôme | Contrôle et action suivante |
| --- | --- |
| `Download paused` ou refus d’un téléchargement ordinaire pour une opération en pause | C’est l’intention enregistrée de l’utilisateur. Après synchronisation des droits, appelez explicitement `resumeDownload(operationId, newCallback)` |
| Aucun démarrage automatique | Vérifiez `automaticResume`, l’indicateur sauvegardé `paused`, la frontière d’autorité synchronisée et une réponse positive de disponibilité de source |
| `Saved download is unavailable or unauthorized` | Chargez le message signé d’origine, les clés et racines fixées. Une référence retirée ou révocation connue invalide l’opération ; les octets sauvegardés n’accordent aucun droit |
| `Attachment provider capacity reached` | Attendez une place active ou adaptez la concurrence configurée ; une pause libère déjà sa place |
| Sources épuisées ou déconnectées | Raccordez une source connectée autorisée possédant une copie complète vérifiée ; les opérations automatiques conservées réessaient avec délais bornés |
| Opération perdue après redémarrage | Vérifiez `resumeAfterRestart`, mêmes identité/cache/historique et journal enregistré avant interruption. Les blocs non sauvegardés peuvent devoir être retéléchargés |
| Cache impossible à ouvrir | Fermez l’autre fournisseur actif et vérifiez identité/schéma du cache. Utilisez un autre cache pour une autre identité ; ne modifiez pas le journal pour contourner sa propriété |

La reprise enregistre un nouveau callback. L’invocation précédente s’est terminée une seule fois et ne peut ensuite annoncer un succès. Source indisponible et pause manuelle sont des états différents. Consultez la [récupération des transferts](doc:attachments#restart).

## Appel sans trames {#rtc}

Vérifiez salon vocal rejoint, permissions certifiées locales/distantes, sessions authentifiées et pump régulier. Vérifiez capacités encodées compatibles, indicateurs caméra/écran et horloge des trames. Réservez trois canaux de datagrammes distincts. Les valeurs par défaut ne capturent aucun périphérique automatiquement : l’application fournit les trames ou ses pipelines. Consultez l’[intégration RTC](doc:rtc#pipelines).

## Aide inaccessible ou recherche vide {#help}

Copiez tout le dossier `Documentation`, dont `DocData` et le bundle graph. Ouvrez `Documentation.html` avec une URL de fichier locale correctement encodée et conservez son fragment `#/en/...` ou `#/fr/...`. Ne copiez pas uniquement le HTML, ne remplacez pas le bootstrap par un module ESM seul et ne dépendez pas d’un CDN. Les restrictions fichiers/stockage d’une WebView peuvent demander une adaptation de l’hôte.

La recherche est locale. Effacez les filtres de langue/contenu actifs avant d’élargir la requête ; les résultats peuvent pointer directement sur la section correspondante. Ctrl+K ouvre la recherche. Si favoris ou notes ne persistent pas, vérifiez la politique de stockage local de l’hôte plutôt que de modifier les IDs de pages.
