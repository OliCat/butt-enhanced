# 📦 Installation BUTT Enhanced sur Debian/Ubuntu

Guide d'installation pour les producteurs utilisant Linux Debian/Ubuntu.

---

## 📋 Prérequis

### Système
- **Debian** 11 (Bullseye) ou supérieur
- **Ubuntu** 20.04 LTS ou supérieur
- Architecture: **amd64** (x86_64)

### Dépendances système

Les dépendances seront installées automatiquement lors de l'installation du package .deb.

Si vous compilez depuis les sources, installez-les avec:

```bash
sudo apt-get update
sudo apt-get install \
    libfltk1.3 \
    libportaudio2 \
    libmp3lame0 \
    libvorbis0a \
    libogg0 \
    libflac++6 \
    libopus0 \
    libsamplerate0 \
    libdbus-1-3 \
    libssl3 \
    libcurl4 \
    libportmidi0 \
    libx11-6
```

---

## 🚀 Installation

### Option 1: Installation depuis le package .deb (Recommandé)

1. **Télécharger le package**
   ```bash
   # Le fichier .deb sera fourni par l'équipe technique
   # Exemple: butt-enhanced_1.45.0-enhanced-1_amd64.deb
   ```

2. **Installer le package**
   ```bash
   sudo dpkg -i butt-enhanced_1.45.0-enhanced-1_amd64.deb
   ```

3. **Corriger les dépendances si nécessaire**
   ```bash
   sudo apt-get install -f
   ```

4. **Vérifier l'installation**
   ```bash
   which butt
   butt --version
   ```

### Option 2: Compilation depuis les sources

Si vous préférez compiler vous-même:

```bash
# 1. Installer les dépendances de développement
sudo apt-get install \
    build-essential \
    autotools-dev \
    autoconf \
    automake \
    libtool \
    pkg-config \
    libfltk1.3-dev \
    libportaudio2-dev \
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
    libx11-dev

# 2. Cloner le dépôt
git clone https://github.com/OliCat/butt-enhanced.git
cd butt-enhanced

# 3. Générer le script configure
autoreconf -fi

# 4. Configurer (sans support AAC sur Debian)
./configure --prefix=/usr --disable-aac

# 5. Compiler
make -j4

# 6. Installer
sudo make install
```

---

## 🎚️ Installation du SDK StereoTool (Optionnel)

Le SDK StereoTool est **optionnel** mais nécessaire pour utiliser les fonctionnalités de traitement audio avancé.

### Licence

- **Usage personnel**: Gratuit
- **Usage professionnel/broadcast**: Licence PRO requise (~€300-500)
- **Cause Commune**: Licence FM Pro disponible

### Installation

1. **Télécharger le SDK Linux**
   - Visitez [www.thimeo.com/stereo-tool/download/](https://www.thimeo.com/stereo-tool/download/)
   - Téléchargez le **SDK Linux** (libStereoTool64.so)

2. **Installer la bibliothèque**
   ```bash
   # Option 1: Installation système (recommandé)
   sudo cp libStereoTool64.so /usr/lib/
   sudo ldconfig
   
   # Option 2: Installation locale
   sudo cp libStereoTool64.so /usr/local/lib/
   sudo ldconfig
   ```

3. **Vérifier l'installation**
   ```bash
   ls -lh /usr/lib/libStereoTool64.so
   # ou
   ls -lh /usr/local/lib/libStereoTool64.so
   ```

### Configuration de la licence

1. **Obtenir la clé de licence**
   - Contactez l'équipe technique de Cause Commune
   - Ou obtenez votre propre licence PRO sur [www.thimeo.com](https://www.thimeo.com/)

2. **Configurer dans BUTT**
   - Lancez BUTT Enhanced
   - Allez dans **Settings → StereoTool**
   - Entrez votre clé de licence dans le champ **License Key**
   - Chargez un preset (.sts) si nécessaire

---

## 🎙️ Utilisation

### Lancement

```bash
butt
```

Ou depuis le menu Applications → Son et Vidéo → BUTT.

### Configuration AES67

1. **Ouvrir les paramètres**
   - Menu: **Settings → AES67**

2. **Configurer le streaming**
   - **IP**: `239.69.145.58` (multicast par défaut)
   - **Port**: `5004`
   - **Sample rate**: `48000 Hz`
   - **Channels**: `2` (stéréo)
   - **Bit depth**: `16` ou `24`

3. **Activer AES67**
   - Cochez **Enable AES67 Output**
   - Le streaming démarre automatiquement

### Configuration StereoTool

1. **Activer StereoTool**
   - Menu: **Settings → StereoTool**
   - Cochez **Enable StereoTool for Streaming** (ou Recording)

2. **Charger un preset**
   - Cliquez sur **Browse** pour sélectionner un fichier .sts
   - Les presets sont disponibles sur [www.stereo-tool.com](https://www.stereo-tool.com/)

3. **Vérifier la licence**
   - Entrez votre clé de licence
   - Le statut doit afficher "Valid license"

---

## 🔧 Dépannage

### Problème: "StereoTool: Could not load library"

**Solution:**
```bash
# Vérifier que la bibliothèque est installée
ls -lh /usr/lib/libStereoTool64.so

# Si absente, installer comme décrit ci-dessus
sudo cp libStereoTool64.so /usr/lib/
sudo ldconfig
```

### Problème: "Failed to initialize audio device"

**Solution:**
```bash
# Vérifier les permissions audio
groups $USER
# L'utilisateur doit être dans le groupe 'audio'

# Ajouter l'utilisateur au groupe audio
sudo usermod -a -G audio $USER
# Déconnexion/reconnexion nécessaire
```

### Problème: "AES67 output not working"

**Vérifications:**
1. Vérifier que le réseau supporte le multicast
2. Vérifier le pare-feu (port 5004 UDP)
3. Vérifier que l'adresse IP multicast est correcte

```bash
# Tester le multicast
ping -c 1 239.69.145.58

# Vérifier le pare-feu
sudo ufw status
sudo ufw allow 5004/udp
```

### Problème: Dépendances manquantes

**Solution:**
```bash
# Réparer les dépendances
sudo apt-get install -f

# Installer manuellement les dépendances manquantes
sudo apt-get install libfltk1.3 libportaudio2 libmp3lame0
```

---

## 📚 Ressources

- **Documentation complète**: [docs/DOCUMENTATION_COMPLETE.md](../docs/DOCUMENTATION_COMPLETE.md)
- **Guide AES67**: [docs/README_AES67_OBS.md](../docs/README_AES67_OBS.md)
- **Référence SDK StereoTool**: [docs/STEREOTOOL_SDK_REFERENCE.md](../docs/STEREOTOOL_SDK_REFERENCE.md)
- **StereoTool**: [www.stereo-tool.com](https://www.stereo-tool.com/)
- **Cause Commune**: [www.causecommune.fm](https://www.causecommune.fm/)

---

## 🆘 Support

Pour toute question ou problème:

1. **GitHub Issues**: [github.com/OliCat/butt-enhanced/issues](https://github.com/OliCat/butt-enhanced/issues)
2. **Contact Cause Commune**: contact@causecommune.fm
3. **Documentation**: Consultez les fichiers dans `docs/`

---

## ⚖️ Licence

- **BUTT Enhanced**: GPL v2
- **StereoTool SDK**: Propriétaire (© Thimeo)
  - Usage personnel: Gratuit
  - Usage professionnel: Licence PRO requise

---

**Bon streaming! 🎙️📻**

