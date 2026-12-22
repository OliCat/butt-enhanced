# 🗺️ ROADMAP v2 (Mise à jour) — BUTT Enhanced (Radio Cause Commune)

**Version** : 2.3 (Étapes 0, 1 & 2 complétées)  
**Date de révision** : Novembre 2026  
**Cible principale** : macOS (Studio Régie AEQ Capitol IP / Mac Studio) & Linux (Serveurs OBS / Voxtral / Whisper)  
**Statut actuel** : Pipeline audio unifié, StereoTool FM Pro, AES67 Unicast/Multicast validé en prod 24h+, Télémétrie Broadcast (PTP/AES67, Santé Icecast, Détecteur de silence visuel), Services `launchd`/`systemd` et Web UI embarquée dans `BUTT.app` opérationnels.

---

## 🎯 Vision & Contexte Studio

BUTT Enhanced a été conçu pour répondre aux besoins broadcast exigeants de **Radio Cause Commune** :
1. **Traitement d'antenne de qualité FM broadcast** intégré directement dans l'encodeur via le SDK Thimeo StereoTool (licence FM PRO).
2. **Distribution multi-flux synchrone** :
   - Flux Icecast direct pour la diffusion antenne / web.
   - Flux réseau **AES67 / Ravenna** (multicast RTP/PTP/SDP/SAP) à destination du serveur Linux OBS régie.
   - Sortie virtuelle **BlackHole 2ch** dédiée pour l'alimentation en direct de Whisper Streaming sans conflit avec l'entrée physique USB de la console AEQ Capitol IP.
3. **Exploitation moderne & découplée** : fonctionnement silencieux en arrière-plan (mode *Headless*) pilotable par une Web UI temps réel sur le réseau du studio.

---

## 📊 Matrice d'Avancement Réel (Octobre 2026)

| Domaine | Fonctionnalité | Statut | Détail technique |
| :--- | :--- | :---: | :--- |
| **Audio Core** | Intégration StereoTool SDK | ✅ **Validé** | Dynamic loading `libStereoTool64.dylib`, licence FM Pro, gestion des presets `.sts`. |
| **Audio Core** | Sortie AES67 / RTP (Unicast & Multicast) | ✅ **Validé** | Détection auto Unicast/Multicast, limiteur anti-rafale (1 ms), `TTL=1`/`DSCP=0` sûrs pour box fibre, SDP RFC 4566. |
| **Audio Core** | Sortie BlackHole Whisper | ✅ **Validé** | Rendu sans copie mémoire superflue vers BlackHole 2ch pour Whisper. |
| **Audio Core** | Synchronisation VU-mètre | ✅ **Validé** | Buffers dédiés post-StereoTool, respect strict du plafonnement à -6 dBFS. |
| **Architecture** | Mode Headless (`-H`) & Graceful Shutdown | ✅ **Validé** | Boucle événementielle non-graphique, capture `SIGINT`/`SIGTERM` async-safe et arrêt propre unifié. |
| **Architecture** | Thread Safety & Timers | ✅ **Validé** | Mutex audio/web protégés, abstraction des timers FLTK/Headless unifiée. |
| **Monitoring** | API REST, WebSockets & Télémétrie | ✅ **Validé** | Serveur Mongoose 20 Hz, métriques AES67/PTP, santé Icecast, détecteur de silence visuel. |
| **UI** | Dashboard Web React (Vite) | ✅ **Validé** | Embarqué dans `BUTT.app`, contrôles complets, bandeau d'alerte Blanc Antenne et persistance config. |
| **Exploitation** | Services Daemon (`launchd` & `systemd`) | ✅ **Validé** | Fichiers `services/` et script `scripts/install_macos_service.sh` embarqués pour démarrage auto. |
| **Packaging** | Bundle macOS & DMG | ✅ **Opérationnel** | Scripts `build_macos_bundle.sh` compilant et signant automatiquement la Web UI embarquée. |
| **Packaging** | Paquet Debian (.deb) | ✅ **Opérationnel** | Arborescence `debian/` (Debian 12/13 `any`), Web UI + `systemd` embarqués et `build_debian_package.sh`. |

---

## 📅 Jalons Progressifs de Déploiement

```mermaid
flowchart LR
    E0["Étape 0 : Qualification Pré-prod\n(Banc d'essai Icecast/AEQ)"] --> E1["Étape 1 : Consolidation Web UI\n(Packaging & Contrôles Audio)"]
    E1 --> E2["Étape 2 : Télémétrie & Exploitation\n(Launchd, Métriques AES67, Alertes)"]
    E2 --> E3["Étape 3 : Écosystème Global\n(Packaging Debian, Whisper Natif)"]
```

---

### ✅ Étape 0 : Qualification Pré-Production & Banc d'Essai (Validée en Production)
*Objectif : Valider la robustesse en condition réelle sans impacter l'antenne directe.*

- [x] **Banc d'essai Icecast secondaire** :
  - Envoi continu d'un flux encodé (Opus/MP3) vers un point de montage de test.
  - Vérification de la continuité du flux sur plusieurs heures (absence de coupure ou de drift).
- [x] **Validation chaîne studio régie** :
  - Console AEQ Capitol IP connectée en USB sur Mac Studio Régie.
  - Récupération du son traité par le serveur Linux OBS via AES67 Unicast (`L24/48000/2`) et recopie vers Mac Studio Voxtral.
  - Stabilisation réseau switch Cisco CBS350 (`0` erreur paquet sur 24h+ avec caméras NDI Mevo Start).
- [x] **Mesure de charge et stabilité** :
  - Surveillance CPU / RAM (maintien < 3% CPU sur Mac Apple Silicon).
  - Validation du *plan de repli à chaud*.

---

### ✅ Étape 1 : Consolidation de la Web UI & Mode Headless (Complétée)
*Objectif : Rendre le pilotage web 100% autonome et intégrer le dashboard dans le bundle.*

#### 1.1 Packaging Web UI embarquée
- [x] Automatiser le build React (`npm run build` dans `web-ui/`) lors de la fabrication du bundle macOS (`build_macos_bundle.sh`).
- [x] Embarquer `dist/` dans `BUTT.app/Contents/Resources/web-ui/` et les presets dans `Contents/Resources/presets/`.
- [x] Mongoose sert automatiquement les fichiers statiques de l'interface via résolution relative au binaire (`_NSGetExecutablePath` / `/proc/self/exe`), indépendamment du répertoire courant.

#### 1.2 Contrôles audio étendus dans la Web UI
- [x] **Sélecteur de carte son / périphérique d'entrée** : Lister et changer dynamiquement la source audio active (AEQ Capitol IP, Loopback, etc.) depuis le navigateur avec persistance dans le fichier `.buttrc`.
- [x] **Gestionnaire de presets StereoTool** : Liste déroulante des fichiers `.sts` stockés en studio (avec cache d'indexation) pour basculer facilement de profil sonore (*Direct Talk*, *Musique*, *Débat*).
- [x] **Sélecteur de serveur Icecast & Toggle AES67** : Basculer entre serveur principal, backup et serveur de test, activer/désactiver AES67 et supporter l'authentification Bearer (`?token=...`).

#### 1.3 Cycle de vie Headless propre (*Graceful Shutdown*)
- [x] Remplacer la fermeture abrupte en mode headless par la capture async-signal-safe des signaux `SIGINT` / `SIGTERM` / `SIGQUIT` et le réveil immédiat de `headless_event_loop_run()`.
- [x] Procédure d'arrêt propre unifiée (`window_main_close_cb`) sur le thread principal : arrêt de Mongoose, flush des enregistrements, déconnexion Icecast, arrêt des flux PortAudio avant libération des instances StereoTool et AES67, et sauvegarde de la configuration.

---

### ✅ Étape 2 : Télémétrie Broadcast & Exploitation Studio (Complétée)
*Objectif : Offrir une visibilité immédiate sur la santé du flux aux équipes régie.*

#### 2.1 Télémétrie dans le Dashboard Web
- [x] **Métriques réseau AES67** : Affichage en direct de la cadence RTP (`pkt/s`), du débit réseau (`Mbps`), de la gigue RFC 3550 (`µs`), des erreurs d'envoi et de l'état de synchronisation PTP IEEE 1588 (offset en `ns` et activation à chaud).
- [x] **Santé du flux Icecast** : Temps de connexion, débit effectif temps réel (`effective_kbps` vs cible), compteur et statut des reconnexions automatiques avec interrupteur d'auto-reconnect.
- [x] **Détecteur de silence visuel** : Bandeau d'alerte rouge clignotant haute visibilité si le signal passe sous le seuil configuré (`-35 dB` à `-70 dB`) pendant plus de $N$ secondes (`3s` à `30s`), réglable directement depuis le dashboard.

#### 2.2 Exploitation comme service d'arrière-plan (*Daemon*)
- [x] Fichier de configuration `launchd` (`services/fr.causecommune.butt-enhanced.plist`) et script d'installation clé en main (`scripts/install_macos_service.sh`) permettant à BUTT Headless (`-H`) de se lancer automatiquement dès le démarrage du Mac de régie.
- [x] Unité `systemd` (`services/butt-enhanced.service`) pour les installations Linux.
- [x] Accès direct sur le réseau local du studio (`BUTT_WEB_BIND=0.0.0.0`, port `8080`).

---

### 🚀 Étape 3 : Évolutions Linux & Écosystème Studio (Moyen/Long Terme)
*Objectif : Déployer la même stack sur les serveurs régie Debian et consolider l'outillage.*

#### 3.1 Déploiement Linux (Debian 12 / 13)
- [x] Finaliser le paquet `.deb` (`build_debian_package.sh`, `debian/control` compat 13 `Architecture: any`, Web UI `/usr/share/butt/web-ui/`, service `systemd` et génération d'archive prête pour Debian depuis macOS).
- [x] Compatibilité Linux PortAudio / `-ldl` (`configure.ac`) et chargement dynamique `libStereoTool64.so` (`_ST_LINUX`, `BUTT_STEREOTOOL_LIB`, `x86_64`/`aarch64`).
- [x] Prise en charge complète du mode headless (`-H`), `systemd --user` et Web UI embarquée prêts pour validation sur serveur Linux OBS / machine Debian cible.

#### 3.2 Intégration Whisper Streaming
- [ ] Évaluation du couplage direct : connecter directement l'instance Whisper locale via socket / IPC plutôt que de dépendre uniquement du loopback BlackHole.
- [ ] Export d'événements de transcription et logs juridiques d'antenne horodatés.

#### 3.3 Dépréciation douce de FLTK
- [ ] À terme, transition vers une architecture purement modulaire :
  - **Moteur BUTT** : daemon léger C++ ultra-performant et temps-réel.
  - **Interface utilisateur** : WebApp studio réactive (React / Tailwind), accessible en local et à distance.

---

## 📈 Critères de Réussite & Tolérances Studio

- **Latence audio interne** : $< 10\text{ ms}$ (AEQ USB $\rightarrow$ DSP StereoTool $\rightarrow$ Sorties).
- **Consommation CPU** : $< 4\%$ sur Apple Silicon M1/M2/M3 avec StereoTool FM Pro actif.
- **Plafonnement dynamique** : niveau crête rigoureusement maintenu à $-6\text{ dBFS}$ sans dépassement numérique (0 dBFS).
- **Disponibilité (Uptime)** : aucune fuite mémoire détectée sur des sessions continues de plus de 72 heures.
- **Récupération automatique** : reconnexion Icecast transparente en moins de 3 secondes après rétablissement réseau.
