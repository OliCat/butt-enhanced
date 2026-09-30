# 🗺️ ROADMAP v2 - BUTT Enhanced

**Version** : 2.0  
**Date** : Janvier 2026  
**Plateforme cible** : macOS, Windows, Linux  
**Vision** : Devenir la solution de broadcasting audio professionnelle de référence pour les radios libres

---

## 🎯 Vision Stratégique

Devenir la solution de **broadcasting audio professionnelle** de référence pour les radios libres, en combinant traitement audio studio et distribution multi-plateforme moderne.

---

## 📅 PHASE 1 - Stabilité & Robustesse (Mois 1-3)

### 1.1 Sécurité & Monitoring

#### Dashboard de monitoring & Contrôle (API REST + UI Web)
- [x] Serveur HTTP léger intégré (Mongoose)
- [x] API JSON pour métriques et contrôle (Start/Stop stream/rec)
- [x] Dashboard Web PoC (React/Vite)
- [ ] Métriques AES67 (latence, paquets perdus, jitter)
- [x] Status StereoTool (CPU, bypass silence)
- [x] VU-meters en temps réel via WebSockets
- [x] Mode Headless (fonctionnement sans GUI native via `-H`)
- [ ] Alertes en cas de dégradation

#### Logging avancé
- Rotations automatiques des logs
- Niveaux de gravité configurable (DEBUG, INFO, WARN, ERROR, CRITICAL)
- Export des logs pour diagnostic
- Filtrage par module/component
- Intégration ELK Stack optionnelle

#### Tests automatisés CI/CD
- GitHub Actions pour builds multi-platformes
- Tests unitaires (Google Test)
- Tests d'intégration audio
- Tests de charge AES67
- Couverture de code > 80%

### 1.2 Distribution

#### Packaging complet
- **macOS** :
  - Signature code (Developer ID)
  - Notarisation Apple pour distribution publique
  - Support ARM64 + x86_64 (Universal Binary)
  - DMG optimisé pour téléchargement
- **Linux** :
  - Packages DEB pour Debian/Ubuntu
  - RPM pour Fedora/RHEL
  - AppImage portable
  - Flatpak pour sandboxing
- **Windows** :
  - Installer MSI/NSIS
  - Signature Authenticode
  - Détection automatique des dépendances

#### Système de mise à jour automatique
- Check de version au démarrage
- Téléchargement et installation automatique
- Rollback en cas d'échec
- Notifications non-intrusives
- Mises à jour delta optimisées

---

## 📅 PHASE 2 - Fonctionnalités Avancées (Mois 3-6)

### 2.1 AES67 Étendu

#### Multi-stream AES67
- Jusqu'à 4 flux simultanés
- Configuration indépendante par flux
- PTP maître/esclave configurable
- Mapping flexible des canaux
- Latence ajustable par flux (0.125-4ms)

#### Support ST 2110
- ST 2110-30 (PCM Audio)
- ST 2110-31 (AES3)
- Alignement avec standards broadcast
- NMOS IS-04 (Device discovery)
- NMOS IS-05 (Connection management)

#### Découverte automatique
- mDNS/Bonjour pour auto-configuration
- SAP enhanced avec métadonnées
- Configuration DHCP option
- Auto-négociation des paramètres

### 2.2 Streaming Étendu

#### Nouveaux codecs
- AAC-HE (High Efficiency) pour bas débit
- Opus à très bas débit (8-16 kbps)
- MPEG-DASH/HLS pour streaming HTTP
- FLAC lossless optionnel

#### Multi-destination streaming
- Redondance vers plusieurs serveurs
- Failover automatique
- Load balancing round-robin
- Monitoring par destination

#### Advanced stream management
- Auto-reconnect intelligent
- Buffer adaptatif (Jitter Buffer)
- QoS avec DSCP/TOS
- Compression adaptative selon bande passante

### 2.3 Whisper AI Intégration

#### Transcription native
- Intégration Whisper directement dans BUTT
- Export en temps réel (WebSockets, fichier texte)
- Métriques de confiance et timestamps
- Multi-langue (support 90+ langues)
- Mode offline pour confidentialité

#### Post-traitement transcription
- Formatage automatique
- Détection de locuteurs
- Export SRT/VTT pour sous-titres
- Correction orthographique contextuelle
- Synthèse de résumés automatiques

---

## 📅 PHASE 3 - Interface & UX (Mois 6-9)

### 3.1 Interface Graphique Moderne

#### Refonte UI/UX (Full Web)
- Migration complète vers une interface Web moderne
- Design "Studio Pro" (inspiré Reaper/Pro Tools)
- Framework : React + Tailwind CSS + Framer Motion
- Mode Headless (fonctionnement sans GUI native)
- Support Multi-écrans & Remote access

#### Preset Management
- Presets par cas d'usage (FM, Streaming, Podcast)
- Import/Export de configurations
- Profils utilisateurs
- Library de presets en ligne (optionnel)
- Versioning des configurations

#### Visualisation avancée
- Spectrum analyzer temps réel
- Spectrogramme en cascade
- Loudness meter (EBU R128)
- Phase correlation meter
- Peak/RMS historiques

### 3.2 Remote Control

#### Contrôle à distance
- API REST/JSON
- Interface web mobile responsive
- Command-line interface avancée
- Documentation OpenAPI/Swagger
- Authentification par API key

#### OSC (Open Sound Control)
- Contrôle depuis logiciel DAW
- Intégration avec surfaces de contrôle (MIDI, OSC)
- Protocol standardisé
- Mapping bidirectionnel

---

## 📅 PHASE 4 - Cross-Platform (Mois 9-12)

### 4.1 Windows Support

#### Portage complet
- WASAPI pour audio (Shared/Exclusive mode)
- Virtual Audio Cable (équivalent BlackHole)
- UI FLTK native Windows
- Support ASIO pour pro audio
- Installation silencieuse (sysadmin)

#### Optimisations Windows
- Services Windows (background)
- Notifications Toast
- Intégration Registry
- Support multi-moniteur

### 4.2 Linux Support

#### Portage complet
- PipeWire/JACK pour audio
- PulseAudio compatibility
- Packages AppImage, Flatpak, Snap
- Support ALSA pro
- Systemd services

#### Optimisations Linux
- AppArmor confinement
- Desktop entry files
- Icon themes integration
- Wayland support

### 4.3 Docker & Cloud

#### Containerisation
- Docker pour déploiement cloud
- Tests automatisés en CI
- Kubernetes-ready pour scaling
- Multi-arch builds (amd64, arm64)

#### Cloud Streaming
- Intégration AWS/Google Cloud pour redondance
- Streaming edge multi-régional
- CDN intégré (Cloudflare, AWS CloudFront)
- Auto-scaling selon charge

---

## 📅 PHASE 5 - Innovation (Mois 12-18)

### 5.1 IA & Machine Learning

#### Traitement audio IA
- Noise reduction IA (similaire Adobe Enhance)
- Voice isolation
- Auto-mixing intelligent
- Détection et suppression de pops/clicks
- Room simulation acoustique

#### Détection automatique
- Détection de silence avancée (ML-based)
- Normalisation loudness (EBU R128)
- Classification audio (musique, parole, bruit)
- Segmentation automatique des segments
- Tagging intelligent des fichiers

### 5.2 Collaboration

#### Remote Broadcasting
- NDI support (Network Device Interface)
- WebRTC pour contribution distante
- Synchronisation multi-sites
- Low-latency (< 50ms)

#### Workflow Collaboration
- Stockage cloud intégré (S3, Google Drive)
- Partage de presets via URL
- Commentaires et annotations audio
- Integration Slack/Discord pour notifications

### 5.3 Analytics & Reporting

#### Analytics temps réel
- Metrics d'audience (streaming)
- Performance audio (bitrate, codec)
- Rapports de santé système
- Export CSV/PDF

#### Reporting avancé
- Rapports de conformité légale
- Logs juridiques (enregistrements légaux)
- Historique des incidents
- Dashboard KPIs

---

## 🎯 Priorités Techniques

### Court Terme (Mois 1-3) 🔴
1. ✅ Dashboard monitoring temps réel
2. ✅ Tests automatisés CI/CD
3. ✅ Signature & notarisation macOS
4. ✅ Logging avancé
5. ✅ Packaging DEB pour Debian

### Moyen Terme (Mois 4-9) 🟡
1. 🔄 Multi-stream AES67
2. 🔄 Transcription Whisper native
3. ✅ Refonte UI moderne (PoC complété, Headless actif)
4. ✅ API REST/JSON
5. 🔄 Nouveaux codecs (AAC-HE, Opus)

### Long Terme (Mois 10+) 🟢
1. 🚀 Windows/Linux support complet
2. 🚀 Support ST 2110 professionnel
3. 🚀 IA & Machine Learning
4. 🚀 NDI & WebRTC
5. 🚀 Cloud & Edge streaming

---

## 📊 Métriques de Succès

### Performance
- **Latence audio** : < 5ms (local), < 50ms (réseau)
- **CPU usage** : < 3% sur Apple M1/M2
- **RAM usage** : < 100 MB
- **Startup time** : < 3 secondes

### Stabilité
- **Uptime** : 99.9% en production
- **MTBF** : > 720h entre crashes
- **Memory leaks** : 0
- **Thread safety** : 100%

### Qualité
- **Code coverage** : > 80%
- **Critical bugs** : 0 en prod
- **Static analysis** : 0 warnings
- **Documentation** : 100% des APIs

### Adoption
- **Radios utilisatrices** : 20+ radios
- **Téléchargements** : 10,000+
- **Stars GitHub** : 500+
- **Issues fermées** : > 90%

---

## 🔮 Vision Future

BUTT Enhanced deviendra la **solution de broadcasting unifiée** pour les radios du futur, combinant :

### 🎚️ Traitement audio studio
- StereoTool SDK (FM Pro)
- IA & Machine Learning
- Processing en temps réel

### 🌐 Distribution multi-protocole
- AES67 (Audio-over-IP)
- ST 2110 (Broadcast standard)
- NDI (Network Device Interface)
- HTTP streaming (Icecast/Shoutcast)

### 🤖 Intelligence artificielle
- Transcription Whisper native
- Noise reduction IA
- Auto-mixing intelligent
- Classification audio

### 🖥️ Interface moderne & intuitive
- UI/UX professionnelle
- Remote control (REST, OSC)
- Multi-platforme (macOS, Windows, Linux)
- Dashboard monitoring temps réel

### ☁️ Cloud & Edge
- Docker & Kubernetes
- Auto-scaling
- CDN intégré
- Analytics avancés

---

## 📝 Notes d'implémentation

### Architecture technique

#### Stack principale
- **Langage** : C++17+
- **UI Framework** : FLTK (actuel) → Qt/GTK (option futur)
- **Audio** : PortAudio + Core Audio/WASAPI/ALSA
- **Réseau** : Boost.Asio / libcurl
- **JSON** : nlohmann/json
- **Tests** : Google Test + Google Mock
- **CI/CD** : GitHub Actions + Docker

#### Dépendances externes
- **StereoTool SDK** : Traitement audio professionnel (optionnel, propriétaire)
- **Whisper** : Transcription IA
- **GStreamer** : Pipeline audio (Linux/OBS)
- **libopus** : Codec Opus
- **libfdk-aac** : Codec AAC

### Processus de développement

#### Git workflow
- `main` : Production stable
- `develop` : Branch de développement
- `feature/*` : Nouvelles fonctionnalités
- `bugfix/*` : Corrections de bugs
- `release/*` : Préparation de releases

#### Quality assurance
- Code review obligatoire (2+ reviewers)
- Tests unitaires requis pour chaque feature
- Tests d'intégration manuels
- Performance testing avant release

### Documentation

#### Documentation technique
- API reference (Doxygen)
- Architecture diagrams (Mermaid)
- Code comments (Doxygen style)
- Contributing guide

#### Documentation utilisateur
- User guide (Markdown/PDF)
- Video tutorials
- FAQ et troubleshooting
- Release notes (Keep a Changelog)

---

## 🤝 Contribution & Communauté

### Pour les développeurs
- Guidelines de contribution (CONTRIBUTING.md)
- Templates de PR/Issue
- Code of Conduct
- Mentorship pour nouveaux contributeurs

### Pour les utilisateurs
- Report de bugs via GitHub Issues
- Feature requests et idées
- Traductions (i18n)
- Feedback et discussions

### Pour la communauté
- Forum Discourse/Mattermost
- Newsletter mensuelle
- Blog et articles
- Présentations à des conférences

---

## 📞 Contact & Support

- **GitHub** : https://github.com/OliCat/butt-enhanced
- **Issues** : https://github.com/OliCat/butt-enhanced/issues
- **Discussions** : https://github.com/OliCat/butt-enhanced/discussions
- **Radio Cause Commune** : https://www.causecommune.fm/

---

## 📜 Licence

Ce projet est licensed sous **GNU General Public License v2.0** - voir [LICENSE](LICENSE) pour les détails.

Note : **StereoTool SDK** n'est PAS inclus et reste propriétaire (© Hans van Zutphen / Thimeo).

---

**Dernière mise à jour** : 6 janvier 2026  
**Version document** : v2.0  
**Status** : En attente de validation

---

<div align="center">

**Made with ❤️ for the free radio community**

🎙️ [Radio Cause Commune](https://www.causecommune.fm/) | 📡 Broadcast Free | 🔓 Open Source

</div>
