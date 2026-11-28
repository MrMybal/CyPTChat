---
id: rtc
title: Voix, caméra et écran
description: Raccorder de vraies sessions CyRTC aux trames encodées ou pipelines natifs de l’hôte.
section: Guides
order: 70
sourceRevision: 2
previous: attachments
next: bridge
---

## Rejoindre et envoyer des trames {#sessions}

Liez `CyPTChat::RTC`. Le fournisseur crée de vraies sessions CyRTC pour les pairs authentifiés autorisés, avec des routes et canaux de datagrammes séparés pour voix/caméra/écran.

```cpp
CyRtcProviderOptions options;
options.onFrame = [](const RtcMediaFrame& frame) {
    // Mettre en file pour décodage/rendu par l'hôte ; garder ce callback bref.
};
auto calls = std::make_shared<CyRtcProvider>(engine, options);
calls->attach(backend);
calls->addPeer(existingSession);
calls->join(voiceChannelId);
calls->setCamera(voiceChannelId, true);
calls->setScreenShare(voiceChannelId, true);
auto errors = calls->pump();
```

Fournissez les trames avec `sendAudioFrame()` et `sendVideoFrame()`, en respectant capacité et horloge négociées. Le retour compte les pairs dont la session réelle a accepté la trame. `RtcMediaFrame` contient salon, pair, piste, horodatage, indicateur de trame clé et données.

## Choisir capacités et périphériques {#pipelines}

Les valeurs par défaut sont PCMU 8 kHz mono / 20 ms pour l’audio et RGBA brut pour la vidéo. Elles démontrent le transport plutôt qu’une configuration vidéo compressée efficace. Choisissez des capacités/codecs compatibles avec votre application. CyPTChat n’ouvre ni microphone, ni caméra, ni capture d’écran.

`configureSession` s’exécute avant le démarrage et permet de raccorder les pipelines Audio/Video ou handlers CyRTC de l’hôte. Gardez-les en vie ; ne démarrez/fermez pas la session depuis ce callback. L’adaptateur continue de filtrer les datagrammes entrants selon les droits actuels.

## Règles des salons et durées de vie {#rooms}

Chaque fournisseur rejoint un seul salon vocal à la fois et crée un maillage de sessions entre pairs. Aucun SFU n’est intégré. Trois canaux de datagrammes à partir de `firstDatagramChannel` (`0x60` par défaut) doivent rester distincts des autres protocoles de l’hôte. Les identifiants de salon évitent les mauvais routages ; les offres simultanées sont départagées de manière déterministe.

Les permissions certifiées actuelles filtrent émission/réception ; `pump()` ferme les appels devenus interdits après changement d’appartenance. Arrêtez le worker et appelez `shutdown()` avant de détruire Engine/backends. Transmettez les callbacks de trames/état aux threads UI/périphériques. Consultez le [cycle de vie](doc:lifecycle#threads).
