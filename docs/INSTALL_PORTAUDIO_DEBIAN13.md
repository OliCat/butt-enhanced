# 🔧 Installation de PortAudio sur Debian 13

Sur Debian 13 (Trixie), le package de développement PortAudio n'est pas disponible dans les dépôts. Il faut le compiler depuis les sources.

## Installation manuelle (avant de créer le .deb)

```bash
# 1. Installer les dépendances de build
sudo apt-get install -y build-essential wget

# 2. Télécharger PortAudio
cd /tmp
wget http://files.portaudio.com/archives/pa_stable_v190700_20210406.tgz

# 3. Extraire et compiler
tar -xzf pa_stable_v190700_20210406.tgz
cd portaudio

# 4. Configurer et compiler
./configure --prefix=/usr/local
make -j4

# 5. Installer
sudo make install
sudo ldconfig

# 6. Vérifier l'installation
ls -lh /usr/local/lib/libportaudio*
ls -lh /usr/local/include/portaudio.h
```

## Vérification

```bash
# Vérifier que les headers sont trouvés
pkg-config --cflags portaudio-2.0 2>/dev/null || echo "pkg-config non disponible, mais headers dans /usr/local/include"

# Vérifier que la bibliothèque est trouvée
ldconfig -p | grep portaudio
```

## Ensuite, créer le package .deb

Une fois PortAudio installé, vous pouvez créer le package :

```bash
cd ~/butt-enhanced
dpkg-buildpackage -b -us -uc
```

Le script `configure` trouvera automatiquement PortAudio dans `/usr/local/`.

---

**Note**: PortAudio sera installé dans `/usr/local/`, ce qui est standard pour les bibliothèques compilées depuis les sources.

