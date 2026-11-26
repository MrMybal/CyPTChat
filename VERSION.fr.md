# CyPTChat 0.1.0

Version source modulaire sous MIT. Le prototype original sans autorité signée est remplacé par le protocole de décisions certifiées décrit ci-dessous.

Statut : **EN DÉVELOPPEMENT**. Ce dépôt distribue les sources et le manuel local anglais/français ; aucune application de chat autonome n’est incluse.

## Implémenté

- Core et FrontendBridge indépendants ; cibles optionnelles Sync, Attachments CyPSend concret et RTC CyRTC concret. Les paquets par composants ne recherchent pas de dépendances sans rapport.
- Événements immuables signés par l’auteur, reçus d’acceptation/refus signés par la racine, révisions de contrôle chaînées, ordre d’autorité persistant et confirmation idempotente des propositions. HLC n’autorise pas les événements.
- Validation des délégations selon l’état actuel, refus après révocation malgré une antidatation malveillante, rotation automatique des époques/clés privées, redistribution scellée et instantanés de permissions pour les médias.
- Projections indexées incrémentales pour l’ingestion ordinaire, récupération historique partielle, contenus chargés de SQLite à la demande, quarantaine bornée et aucun plafond fixe d’historique accepté. Le démarrage vérifie le journal persistant et reconstruit les projections.
- Files réseau bornées, réconciliation de métadonnées indexées, publication automatique des propositions/décisions, réparation de la fin du journal temps réel après saturation, demandes explicites de vues, curseurs HLC/ID stables, reconnexion optionnelle et notifications d’expiration éphémère.
- Aller-retour des propositions/reçus par segments appartenant à un écrivain, vérification des sommes/signatures, dédoublonnage et reprise des fins interrompues.
- Transferts réels CyPSend vérifiés BLAKE3, découverte authentifiée des sources connectées, basculement automatique borné, reprise des blocs revérifiés entre sources/redémarrages, pause/reprise manuelles avec état durable et migration, démarrage automatique conditionné par les droits synchronisés récents et une source disponible, délais/concurrence configurables, journal lié à l’identité et propriété exclusive du cache, attente de fin d’écrivain, progression, relais des caches vérifiés, rejet d’offres non sollicitées, annulation/expiration et contrôle des révocations.
- Sessions réelles CyRTC voix/caméra/écran, pistes de datagrammes indépendantes, identifiants de salon, filtres entrants de permissions, résolution des offres simultanées, API de trames encodées et raccordement aux pipelines de l’hôte.
- AST CommonMark/GFM avec mentions et gestion des URL, JSON-RPC groupé et index de pièces jointes indépendant de la vue.
- Symboles C privés pour éviter les collisions avec les bibliothèques C de l’application hôte.

## Contrat de sécurité et de disponibilité

Le propriétaire de guilde fixé est l’autorité d’autorisation de confiance. Il ordonne les décisions dans sa propre base durable et signe ID d’événement, ordre de décision, révision/frontière de contrôle et indicateur d’acceptation. Un membre révoqué ne peut obtenir une nouvelle acceptation en modifiant HLC. Les contenus réellement acceptés avant révocation restent des enregistrements historiques valides ; les droits actuels filtrent toujours récupération et affichage.

Ce modèle privilégie l’autorisation durable stricte : les auteurs hors ligne peuvent créer et synchroniser des propositions, mais elles ne deviennent des messages acceptés qu’après décision de l’autorité. P2P n’impose aucun exécutable serveur ; le propriétaire peut être un pair ordinaire ou un service hôte. Aucun consensus byzantin entre autorités concurrentes ni révocation instantanée d’une partition inaccessible n’est garanti. Une seule autorité écrivaine et une identité d’appareil par écrivain sont nécessaires. Ne clonez pas bases/graines d’autorité vers des écrivains hors ligne simultanés.

Les textes et clés déjà divulgués ne peuvent être rappelés. À réception d’une perte certifiée de droit de lecture, le propriétaire bloque les nouveaux contenus privés jusqu’à rotation des clés concernées et transmet l’historique de contrôle terminal au pair retiré. Les adaptateurs média appliquent les derniers droits certifiés disponibles localement et arrêtent/refusent les médias à réception de la révocation. Métadonnées de contrôle, auteurs, dates et libellés de réactions restent visibles aux participants du dossier ; corps privés, références et miniatures des pièces jointes sont chiffrés.

La bibliothèque ne possède ni boucle applicative, ni périphérique physique, ni backend réseau obligatoire. L’hôte fournit authentification du transport, planification, rendu et éventuellement pipelines de capture/codecs. JSON-RPC est une frontière UI locale de confiance. Les bornes de taille/profondeur/files refusent les entrées excessives plutôt qu’une allocation indéfinie. Les métadonnées augmentent avec l’historique conservé ; les contenus restent sur disque et la validation du démarrage est proportionnelle à l’historique.

## Compatibilité et couverture

Les limites pratiques incluent découverte des fichiers parmi les pairs connectés uniquement, une source à la fois, au plus 4 096 opérations persistantes, aucun quota/éviction du cache complet, hashage synchrone sur le worker du fournisseur, démarrage proportionnel à l’historique et un salon vocal/maillage de pairs par fournisseur RTC. L’hôte fournit réseau authentifié, capture/codecs, protection disque et boucle applicative. Consultez le [guide des limites](Documentation/Documentation.html#/fr/limits).

L’enveloppe d’événement contient désormais un reçu d’autorité optionnel. Les anciennes enveloppes à deux éléments sont décodées comme propositions, jamais comme messages confirmés. Les bases du prototype non signé les rouvrent en attente ; n’autorisez pas aveuglément l’ancien historique non fiable à la migration. Signatures de contrôle et hashes de reçus ne sont pas interchangeables avec l’ancien modèle HLC.

Le [relevé de validation](docs/Validation.md) précise les compilateurs exécutés, la couverture CyPSend/CyRTC réelle et les plateformes exigeant encore une exécution native. Des tests réussis n’impliquent ni audit cryptographique indépendant ni certification des backends/périphériques de production.

Signalez les problèmes reproductibles dans le [suivi des problèmes](https://github.com/MrMybal/CyPTChat/issues) ; les limites documentées ne constituent pas un inventaire complet des bugs.
