# 🎧 Guide de test AES67 depuis un Mac récepteur

Ce guide explique comment recevoir et tester le flux AES67 émis par BUTT depuis un autre Mac sur le même réseau local.

## 📋 Prérequis

### 1. Vérifier la connectivité réseau

Sur le Mac récepteur, vérifiez que vous êtes sur le même réseau local que la machine émettrice :

```bash
# Vérifier votre adresse IP
ifconfig | grep "inet "

# Tester la connectivité avec la machine émettrice (remplacez par l'IP de l'émetteur)
ping <IP_EMETTEUR>
```

### 2. Installer les outils nécessaires

#### Option A : ffmpeg (recommandé - le plus simple)

```bash
# Installer via Homebrew
brew install ffmpeg
```

#### Option B : GStreamer (alternative)

```bash
brew install gstreamer gst-plugins-base gst-plugins-good gst-plugins-bad gst-plugins-ugly
```

---

## 🎯 Méthode 1 : Réception avec ffmpeg (recommandée)

### Écouter en temps réel

```bash
# Commande de base pour écouter le flux AES67
ffmpeg -protocol_whitelist file,udp,rtp \
       -i rtp://239.69.145.58:5004 \
       -f s16le -ar 48000 -ac 2 - \
       | ffplay -f s16le -ar 48000 -ac 2 -
```

**Explication des paramètres :**
- `rtp://239.69.145.58:5004` : Adresse multicast et port par défaut
- `-f s16le` : Format 16-bit little-endian (ffmpeg convertit automatiquement depuis L24)
- `-ar 48000` : Sample rate 48 kHz
- `-ac 2` : 2 canaux (stéréo)

### Enregistrer dans un fichier

```bash
# Enregistrer en WAV
ffmpeg -protocol_whitelist file,udp,rtp \
       -i rtp://239.69.145.58:5004 \
       -f wav -ar 48000 -ac 2 \
       test_aes67_$(date +%Y%m%d_%H%M%S).wav
```

### Écouter via les haut-parleurs du Mac

```bash
# Envoyer directement vers Core Audio
ffmpeg -protocol_whitelist file,udp,rtp \
       -i rtp://239.69.145.58:5004 \
       -f s16le -ar 48000 -ac 2 - \
       | ffplay -f s16le -ar 48000 -ac 2 -nodisp -autoexit -
```

---

## 🎯 Méthode 2 : Réception avec GStreamer

Si vous avez installé GStreamer :

```bash
gst-launch-1.0 udpsrc multicast-group=239.69.145.58 port=5004 \
    caps="application/x-rtp,media=audio,clock-rate=48000,encoding-name=L24,channels=2" \
    ! rtpL24depay \
    ! audioconvert \
    ! audioresample \
    ! osxaudiosink
```

---

## 🔍 Diagnostic et vérification

### 1. Vérifier que les paquets arrivent

```bash
# Écouter les paquets UDP multicast sur le port 5004
sudo tcpdump -i any -n udp port 5004

# Ou avec une interface spécifique (remplacez en0 par votre interface)
sudo tcpdump -i en0 -n udp port 5004
```

Vous devriez voir des paquets réguliers si le flux est actif.

### 2. Vérifier l'adhésion au groupe multicast

```bash
# Vérifier les groupes multicast actifs
netstat -g

# Vous devriez voir 239.69.145.58 dans la liste
```

### 3. Test avec un outil réseau simple

```bash
# Écouter avec netcat (pour voir les données brutes)
nc -u -l 5004

# Note: netcat ne gère pas le multicast directement, utilisez plutôt tcpdump ou ffmpeg
```

---

## 🐛 Dépannage

### Problème : "No route to host" ou "Connection refused"

**Solutions :**
1. Vérifiez que les deux machines sont sur le même réseau local
2. Vérifiez le pare-feu macOS :
   ```bash
   # Vérifier les règles de pare-feu
   sudo /usr/libexec/ApplicationFirewall/socketfilterfw --listapps
   
   # Autoriser ffmpeg si nécessaire
   sudo /usr/libexec/ApplicationFirewall/socketfilterfw --add /usr/local/bin/ffmpeg
   ```

### Problème : Pas de son ou son déformé

**Solutions :**
1. Vérifiez que le sample rate correspond (48000 Hz)
2. Vérifiez le nombre de canaux (2 pour stéréo)
3. Essayez de forcer le format :
   ```bash
   ffmpeg -protocol_whitelist file,udp,rtp \
          -i rtp://239.69.145.58:5004 \
          -f s24le -ar 48000 -ac 2 - \
          | ffplay -f s24le -ar 48000 -ac 2 -
   ```

### Problème : "Protocol not found" avec ffmpeg

**Solution :** Utilisez la version complète de ffmpeg avec support RTP :
```bash
# Vérifier les protocoles supportés
ffmpeg -protocols | grep rtp

# Si rtp n'est pas listé, réinstallez ffmpeg avec toutes les options
brew reinstall ffmpeg --with-libvpx --with-libvorbis
```

---

## 📊 Script de test automatisé

Créez un script `test_aes67.sh` :

```bash
#!/bin/bash

# Configuration
MULTICAST_IP="239.69.145.58"
PORT="5004"
SAMPLE_RATE="48000"
CHANNELS="2"

echo "🎧 Test de réception AES67"
echo "=========================="
echo "IP multicast: $MULTICAST_IP"
echo "Port: $PORT"
echo "Sample rate: $SAMPLE_RATE Hz"
echo "Canaux: $CHANNELS"
echo ""
echo "Appuyez sur Ctrl+C pour arrêter"
echo ""

# Test avec ffmpeg
ffmpeg -protocol_whitelist file,udp,rtp \
       -i rtp://${MULTICAST_IP}:${PORT} \
       -f s16le -ar ${SAMPLE_RATE} -ac ${CHANNELS} - \
       | ffplay -f s16le -ar ${SAMPLE_RATE} -ac ${CHANNELS} -nodisp -autoexit -
```

Rendez-le exécutable :
```bash
chmod +x test_aes67.sh
./test_aes67.sh
```

---

## ✅ Checklist de test

- [ ] Les deux machines sont sur le même réseau local
- [ ] Le pare-feu macOS autorise les connexions UDP
- [ ] ffmpeg est installé et fonctionnel
- [ ] Le flux AES67 est activé sur la machine émettrice
- [ ] Les paquets UDP arrivent (vérifié avec tcpdump)
- [ ] Le son est audible et de bonne qualité
- [ ] Pas de décalage ou de distorsion

---

## 📝 Notes importantes

1. **Multicast loopback** : Si vous testez sur la même machine que l'émetteur, assurez-vous que `multicast_loopback` est activé dans la configuration BUTT.

2. **TTL** : Le TTL par défaut est 32, ce qui devrait suffire pour un réseau local. Si vous avez des problèmes, augmentez-le dans la configuration BUTT.

3. **Interface réseau** : Si votre Mac a plusieurs interfaces réseau, vous devrez peut-être spécifier l'interface :
   ```bash
   # Spécifier l'interface (remplacez en0)
   ffmpeg -protocol_whitelist file,udp,rtp \
          -i rtp://239.69.145.58:5004?localaddr=192.168.1.100 \
          -f s16le -ar 48000 -ac 2 - \
          | ffplay -f s16le -ar 48000 -ac 2 -
   ```

4. **Performance** : Sur un réseau local, la latence devrait être très faible (< 10ms). Si vous constatez des problèmes de latence, vérifiez la charge CPU et réseau.

---

## 🎯 Cas d'usage avancés

### Intégration avec OBS Studio

Si vous voulez utiliser le flux dans OBS Studio, vous pouvez créer un sink audio virtuel :

```bash
# Créer un sink PulseAudio (si installé)
# Note: macOS utilise Core Audio, pas PulseAudio nativement
# Vous devrez peut-être utiliser Soundflower ou BlackHole comme intermédiaire
```

### Enregistrement continu

```bash
# Enregistrer avec rotation horaire
while true; do
    filename="aes67_$(date +%Y%m%d_%H%M%S).wav"
    ffmpeg -protocol_whitelist file,udp,rtp \
           -i rtp://239.69.145.58:5004 \
           -f wav -ar 48000 -ac 2 \
           -t 3600 \
           "$filename"
    sleep 1
done
```

---

## 📞 Support

Si vous rencontrez des problèmes :
1. Vérifiez les logs de BUTT sur la machine émettrice
2. Vérifiez que AES67 est bien activé dans l'interface BUTT
3. Vérifiez les paramètres réseau (IP, port, TTL)
4. Consultez la documentation principale dans `README_AES67_OBS.md`

