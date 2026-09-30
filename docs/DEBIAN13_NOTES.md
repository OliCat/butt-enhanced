# 📝 Notes pour Debian 13 (Trixie)

## Problème avec libportaudio

Sur Debian 13, le nom du package de développement PortAudio peut avoir changé.

### Vérifier le nom exact du package

```bash
# Chercher tous les packages portaudio disponibles
apt-cache search portaudio | grep dev

# Ou chercher spécifiquement
apt-cache search libportaudio
```

### Noms possibles selon la version

- **Debian 11/12**: `libportaudio2-dev`
- **Debian 13**: `portaudio19-dev` ✅ (confirmé)
- **Alternative**: Le package peut avoir été renommé ou déplacé

### Solution si le package n'existe pas

Si aucun package de développement n'est disponible, vous pouvez :

1. **Installer depuis les sources** :
```bash
# Télécharger PortAudio
wget http://files.portaudio.com/archives/pa_stable_v190700_20210406.tgz
tar -xzf pa_stable_v190700_20210406.tgz
cd portaudio
./configure && make && sudo make install
```

2. **Modifier debian/control** pour utiliser un package alternatif ou compiler PortAudio comme dépendance

### Autres packages à vérifier sur Debian 13

Certains noms de packages peuvent avoir changé :

```bash
# Vérifier tous les packages nécessaires
apt-cache search libfltk | grep dev
apt-cache search libmp3lame | grep dev
apt-cache search libvorbis | grep dev
apt-cache search libopus | grep dev
apt-cache search libflac | grep dev
apt-cache search libsamplerate | grep dev
```

### Mettre à jour debian/control

Si vous trouvez des noms différents, modifiez `debian/control` en conséquence.

---

**Date**: Novembre 2024  
**Debian Version**: 13 (Trixie)

