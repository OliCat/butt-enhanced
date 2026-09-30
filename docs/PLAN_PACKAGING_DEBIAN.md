# 📦 Plan de Packaging Debian pour BUTT Enhanced

Document technique pour créer et distribuer un package .deb de BUTT Enhanced pour les producteurs sous Linux Debian.

---

## 🎯 Objectif

Créer un package `.deb` facilement installable pour les producteurs de Cause Commune utilisant Linux Debian, avec support AES67 et StereoTool SDK.

---

## 📋 Structure Créée

### Fichiers de packaging Debian

```
debian/
├── control          # Métadonnées du package et dépendances
├── changelog        # Historique des versions
├── rules            # Règles de compilation et installation
├── compat           # Version de debhelper
├── copyright        # Informations de licence
└── install          # Fichiers à installer
```

### Scripts et documentation

- `build_debian_package.sh` - Script automatisé pour créer le .deb
- `docs/INSTALLATION_DEBIAN.md` - Guide d'installation pour les producteurs
- `docs/PLAN_PACKAGING_DEBIAN.md` - Ce document

### Modifications du code

- `src/stereo_tool.cpp` - Adaptation pour chercher `libStereoTool64.so` sur Linux

---

## 🔧 Étapes pour Créer le Package

### 1. Préparation de l'environnement

Sur une machine Debian/Ubuntu:

```bash
# Installer les outils de packaging
sudo apt-get update
sudo apt-get install dpkg-dev debhelper build-essential

# Installer les dépendances de build
sudo apt-get install \
    autotools-dev autoconf automake libtool pkg-config \
    libfltk1.3-dev libportaudio2-dev libmp3lame-dev \
    libvorbis-dev libogg-dev libflac-dev libopus-dev \
    libsamplerate0-dev libdbus-1-dev libssl-dev \
    libcurl4-openssl-dev libportmidi-dev gettext libx11-dev
```

### 2. Obtenir le SDK StereoTool Linux

**Important**: Le SDK StereoTool n'est **PAS inclus** dans le package .deb car:
- C'est une bibliothèque propriétaire
- La licence doit être gérée séparément
- L'utilisateur doit l'installer manuellement

**Pour le producteur:**
1. Télécharger `libStereoTool64.so` depuis [www.thimeo.com](https://www.thimeo.com/stereo-tool/download/)
2. Placer dans `/usr/lib/` ou `/usr/local/lib/`
3. Exécuter `sudo ldconfig`

### 3. Créer le package

```bash
# Dans le répertoire du projet
cd /chemin/vers/butt-enhanced

# Utiliser le script automatisé
./build_debian_package.sh

# Ou manuellement
dpkg-buildpackage -b -us -uc
```

Le package sera créé dans le répertoire parent: `butt-enhanced_1.45.0-enhanced-1_amd64.deb`

### 4. Tester le package

```bash
# Sur une machine Debian/Ubuntu de test
sudo dpkg -i butt-enhanced_1.45.0-enhanced-1_amd64.deb

# Corriger les dépendances si nécessaire
sudo apt-get install -f

# Tester l'installation
butt --version
```

---

## 📦 Contenu du Package

### Fichiers installés

- `/usr/bin/butt` - Exécutable principal
- `/usr/share/man/man1/butt.1` - Page de manuel
- `/usr/share/applications/butt.desktop` - Fichier .desktop (menu)
- `/usr/share/icons/...` - Icônes
- `/usr/share/pixmaps/...` - Pixmaps

### Dépendances runtime

Le package dépend de:
- libfltk1.3, libportaudio2, libmp3lame0
- libvorbis0a, libogg0, libflac++6, libopus0
- libsamplerate0, libdbus-1-3, libssl3, libcurl4
- libportmidi0, libx11-6

Toutes ces dépendances sont disponibles dans les dépôts Debian/Ubuntu standard.

---

## ⚠️ Points Importants

### SDK StereoTool

1. **Non inclus dans le package**
   - Le SDK est propriétaire et ne peut pas être distribué
   - L'utilisateur doit l'installer séparément

2. **Chemins de recherche**
   Le code cherche la bibliothèque dans cet ordre:
   - `/usr/lib/libStereoTool64.so`
   - `/usr/local/lib/libStereoTool64.so`
   - `/usr/lib/x86_64-linux-gnu/libStereoTool64.so`
   - Chemins de développement (pour les tests)

3. **Licence**
   - Cause Commune a une licence FM Pro
   - Le producteur doit utiliser la clé de licence fournie
   - Configuration dans BUTT: Settings → StereoTool → License Key

### Support AAC

- **Désactivé par défaut** (`--disable-aac` dans debian/rules)
- Debian n'inclut pas libfdk-aac dans les dépôts officiels
- Si nécessaire, peut être activé en modifiant `debian/rules`

### Architecture

- **Actuellement**: amd64 (x86_64) uniquement
- Pour ARM64 (Raspberry Pi, etc.), modifier `debian/control` et recompiler

---

## 📝 Distribution au Producteur

### Option 1: Fichier .deb direct

1. Créer le package comme décrit ci-dessus
2. Transférer le fichier `.deb` au producteur
3. Le producteur installe avec: `sudo dpkg -i butt-enhanced_*.deb`

### Option 2: Dépôt Debian (avancé)

Pour une distribution plus professionnelle:

1. Créer un dépôt Debian privé
2. Signer les packages avec GPG
3. Le producteur ajoute le dépôt à `/etc/apt/sources.list.d/`
4. Installation avec `apt-get install butt-enhanced`

### Documentation à fournir

1. **Guide d'installation**: `docs/INSTALLATION_DEBIAN.md`
2. **SDK StereoTool**: Instructions pour télécharger et installer
3. **Clé de licence**: Fournie par l'équipe technique de Cause Commune

---

## 🔍 Vérifications Post-Installation

### Checklist pour le producteur

- [ ] Package installé sans erreur
- [ ] Commande `butt` accessible
- [ ] Interface graphique fonctionne
- [ ] SDK StereoTool installé (`ls /usr/lib/libStereoTool64.so`)
- [ ] Clé de licence configurée dans BUTT
- [ ] AES67 configuré et testé
- [ ] Audio d'entrée détecté

### Tests fonctionnels

```bash
# Test 1: Vérifier l'exécutable
butt --version

# Test 2: Vérifier StereoTool
ls -lh /usr/lib/libStereoTool64.so

# Test 3: Lancer l'interface
butt

# Test 4: Vérifier les dépendances
ldd /usr/bin/butt
```

---

## 🐛 Dépannage Courant

### Erreur: "dpkg: error processing package"

```bash
# Réparer les dépendances
sudo apt-get install -f
```

### Erreur: "StereoTool: Could not load library"

```bash
# Installer le SDK StereoTool
sudo cp libStereoTool64.so /usr/lib/
sudo ldconfig
```

### Erreur: "Failed to initialize audio device"

```bash
# Ajouter l'utilisateur au groupe audio
sudo usermod -a -G audio $USER
# Déconnexion/reconnexion nécessaire
```

---

## 📚 Ressources

- **Debian Packaging Guide**: https://www.debian.org/doc/manuals/packaging-tutorial/
- **debian/rules**: https://www.debian.org/doc/debian-policy/ch-source.html#s-debianrules
- **StereoTool SDK**: https://www.thimeo.com/stereo-tool/
- **Cause Commune**: https://www.causecommune.fm/

---

## ✅ Checklist de Création du Package

- [x] Structure `debian/` créée
- [x] Fichiers de contrôle configurés
- [x] Code adapté pour Linux (libStereoTool64.so)
- [x] Script de build créé
- [x] Documentation d'installation créée
- [ ] Package testé sur Debian
- [ ] Package testé sur Ubuntu
- [ ] SDK StereoTool testé
- [ ] Documentation fournie au producteur

---

**Date de création**: Novembre 2024  
**Mainteneur**: Radio Cause Commune  
**Version**: 1.45.0-enhanced-1

