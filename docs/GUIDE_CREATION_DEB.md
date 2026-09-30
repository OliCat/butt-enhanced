# 📦 Guide Rapide: Créer le Package .deb

Guide étape par étape pour créer le package .deb de BUTT Enhanced sur Debian.

---

## 🚀 Étapes Rapides

### 1. Préparer l'environnement Debian

Sur une machine Debian/Ubuntu (ou dans une VM/Docker) :

```bash
# Mettre à jour le système
sudo apt-get update
sudo apt-get upgrade -y

# Installer les outils de packaging
sudo apt-get install -y dpkg-dev debhelper build-essential

# Installer les dépendances de build
sudo apt-get install -y \
    autotools-dev \
    autoconf \
    automake \
    libtool \
    pkg-config \
    libfltk1.3-dev \
    libmp3lame-dev \
    libvorbis-dev \
    libogg-dev \
    libflac-dev \
    libopus-dev \
    libsamplerate0-dev \
    libdbus-1-dev \
    libssl-dev \
    libcurl4-openssl-dev \
    libportmidi-dev \
    gettext \
    libx11-dev \
    portaudio19-dev
```

### 2. Transférer le code source

```bash
# Option A: Via git (si le repo est disponible)
git clone https://github.com/OliCat/butt-enhanced.git
cd butt-enhanced

# Option B: Via archive tar.gz
# Sur macOS: créer l'archive (exclure docs, dev, scripts)
# IMPORTANT: Créer l'archive dans le répertoire parent pour éviter l'erreur
cd ..
tar -czf butt-enhanced.tar.gz \
    --exclude='butt-enhanced/.git' \
    --exclude='butt-enhanced/build' \
    --exclude='butt-enhanced/*.o' \
    --exclude='butt-enhanced/docs' \
    --exclude='butt-enhanced/dev' \
    --exclude='butt-enhanced/scripts' \
    --exclude='butt-enhanced/autom4te.cache' \
    --exclude='butt-enhanced/config.h' \
    --exclude='butt-enhanced/config.log' \
    --exclude='butt-enhanced/config.status' \
    --exclude='butt-enhanced/*.tar.gz' \
    butt-enhanced
cd butt-enhanced

# Transférer sur Debian (scp, USB, etc.)
# Puis sur Debian:
tar -xzf butt-enhanced.tar.gz
cd butt-enhanced
```

### 3. Créer le package .deb

```bash
# Utiliser le script automatisé (recommandé)
chmod +x build_debian_package.sh
./build_debian_package.sh

# OU manuellement
dpkg-buildpackage -b -us -uc
```

Le package sera créé dans le répertoire parent : `butt-enhanced_1.45.0-enhanced-1_amd64.deb`

### 4. Vérifier le package

```bash
# Vérifier le contenu
dpkg -c ../butt-enhanced_*.deb

# Vérifier les dépendances
dpkg -I ../butt-enhanced_*.deb
```

---

## 📋 Checklist Avant Distribution

- [ ] Package créé sans erreur
- [ ] Taille du package raisonnable (< 10 MB généralement)
- [ ] Dépendances listées correctement
- [ ] Documentation fournie au producteur

---

## 📦 Ce qui sera dans le package

Le package .deb installera :
- `/usr/bin/butt` - L'exécutable principal
- `/usr/share/man/man1/butt.1` - Page de manuel
- `/usr/share/applications/butt.desktop` - Fichier menu
- `/usr/share/icons/...` - Icônes

**Note importante** : Le SDK StereoTool (`libStereoTool64.so`) n'est **PAS inclus** dans le package.

---

## ⚠️ Points Importants

### SDK StereoTool

Le SDK doit être installé **séparément** par le producteur :

1. Télécharger `libStereoTool64.so` depuis [thimeo.com](https://www.thimeo.com/stereo-tool/download/)
2. Installer dans `/usr/lib/` ou `/usr/local/lib/`
3. Exécuter `sudo ldconfig`

### Documentation à Fournir

Fournir au producteur :
1. Le fichier `.deb`
2. Le guide d'installation : `docs/INSTALLATION_DEBIAN.md`
3. Instructions pour installer le SDK StereoTool
4. La clé de licence StereoTool (si applicable)

---

## 🔧 Dépannage

### Erreur: "dpkg-buildpackage: command not found"

```bash
sudo apt-get install dpkg-dev debhelper
```

### Erreur: "Could not find libogg"

```bash
sudo apt-get install libogg-dev
```

### Erreur: "autoreconf: command not found"

```bash
sudo apt-get install autotools-dev autoconf automake libtool
```

---

## 📚 Ressources

- **Guide d'installation producteur**: `docs/INSTALLATION_DEBIAN.md`
- **Plan technique complet**: `docs/PLAN_PACKAGING_DEBIAN.md`
- **Script de build**: `build_debian_package.sh`

---

**Bon packaging ! 📦**

