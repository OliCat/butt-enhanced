# 🔧 Configuration de l'interface réseau pour AES67

Ce guide explique comment configurer l'interface réseau pour l'émission AES67 lorsque votre Mac a plusieurs interfaces (WiFi et Ethernet).

## 🎯 Problème

Si votre Mac a plusieurs interfaces réseau (par exemple WiFi et Ethernet), le système peut choisir la mauvaise interface par défaut pour l'émission multicast AES67. Il faut donc spécifier explicitement l'interface à utiliser.

## 📋 Étape 1 : Identifier les interfaces réseau

### Sur le Mac émetteur (studio)

```bash
# Lister toutes les interfaces réseau
ifconfig

# Ou plus simplement, voir les interfaces actives
ifconfig | grep -E "^[a-z]|inet " | grep -B 1 "inet "
```

Vous devriez voir quelque chose comme :
```
en0: flags=8863<UP,BROADCAST,SMART,RUNNING,SIMPLEX,MULTICAST> mtu 1500
	inet 192.168.1.100 netmask 0xffffff00 broadcast 192.168.1.255
	# ^^^ Interface Ethernet (probablement celle que vous voulez)

en1: flags=8863<UP,BROADCAST,SMART,RUNNING,SIMPLEX,MULTICAST> mtu 1500
	inet 10.0.0.50 netmask 0xffffff00 broadcast 10.0.0.255
	# ^^^ Interface WiFi (probablement sur un autre réseau)
```

### Identifier l'interface Ethernet

L'interface Ethernet est généralement `en0` ou `en1`. Pour être sûr :

```bash
# Voir uniquement les interfaces Ethernet
ifconfig | grep -A 5 "^en"

# Ou voir les routes pour identifier l'interface par défaut
netstat -rn | grep default
```

**Note importante** : Notez l'**adresse IP** de l'interface Ethernet (par exemple `192.168.1.100`), vous en aurez besoin pour la configuration.

## ⚙️ Étape 2 : Configurer l'interface dans BUTT

### Méthode 1 : Via l'interface graphique BUTT

1. Ouvrez BUTT
2. Allez dans les **Paramètres AES67**
3. Trouvez le champ **"Interface réseau"** (ou "Network Interface")
4. Entrez l'**adresse IP** de l'interface Ethernet (par exemple : `192.168.1.100`)
   - ⚠️ **Important** : Entrez l'adresse IP, pas le nom de l'interface (en0, en1, etc.)
5. Sauvegardez les paramètres
6. Redémarrez BUTT ou désactivez/réactivez AES67

### Méthode 2 : Via le fichier de configuration

Le fichier de configuration BUTT se trouve généralement dans :
- `~/.buttrc` ou
- `~/Library/Application Support/butt/buttrc`

Éditez ce fichier et ajoutez/modifiez la ligne :

```ini
[aes67]
active = 1
ip = 239.69.145.58
port = 5004
iface = 192.168.1.100    # <-- Adresse IP de l'interface Ethernet
ttl = 32
dscp = 46
loopback = 0
```

**Important** : 
- `iface` doit contenir l'**adresse IP** de l'interface (ex: `192.168.1.100`)
- **Pas** le nom de l'interface (ex: `en0`)

## ✅ Étape 3 : Vérifier la configuration

### Vérifier dans les logs BUTT

Au démarrage de BUTT, vous devriez voir dans les logs :

```
✅ AES67: Interface réseau pré-configurée: 192.168.1.100
✅ AES67: Interface multicast configurée: 192.168.1.100
```

Si vous voyez :
```
⚠️  AES67: Aucune interface configurée - utilisation interface par défaut
```

Cela signifie que l'interface n'est pas configurée correctement.

### Tester l'émission

Sur le Mac émetteur, vous pouvez vérifier que les paquets partent bien de la bonne interface :

```bash
# Écouter les paquets UDP sur l'interface Ethernet
sudo tcpdump -i en0 -n udp port 5004

# Vous devriez voir des paquets réguliers si AES67 est actif
```

## 🔍 Dépannage

### Problème : L'interface n'est pas prise en compte

**Solutions :**
1. Vérifiez que vous avez entré l'**adresse IP** et non le nom de l'interface
2. Vérifiez que l'adresse IP est correcte : `ifconfig en0 | grep "inet "`
3. Redémarrez BUTT complètement (quittez et relancez)
4. Vérifiez les logs au démarrage pour voir si l'interface est bien configurée

### Problème : "Adresse interface invalide"

**Solution :** Vérifiez que l'adresse IP est au format correct (ex: `192.168.1.100`, pas `192.168.1.100/24`)

### Problème : Les paquets partent toujours de la mauvaise interface

**Solutions :**
1. Désactivez temporairement le WiFi pour forcer l'utilisation d'Ethernet
2. Vérifiez l'ordre des interfaces dans les préférences système macOS
3. Utilisez `route` pour vérifier la table de routage :
   ```bash
   netstat -rn | grep 239.69.145.58
   ```

## 📝 Exemple complet

### Configuration typique

**Mac Studio avec :**
- Interface Ethernet (`en0`) : `192.168.1.100` → **Réseau du studio**
- Interface WiFi (`en1`) : `10.0.0.50` → **Réseau différent**

**Configuration BUTT :**
```ini
[aes67]
active = 1
ip = 239.69.145.58
port = 5004
iface = 192.168.1.100    # IP de l'interface Ethernet
ttl = 32
dscp = 46
loopback = 0
```

**Résultat :** Les paquets AES67 partiront de l'interface Ethernet (`192.168.1.100`) vers le réseau du studio.

## 🎯 Test depuis un autre Mac

Une fois l'interface configurée, testez depuis un autre Mac sur le même réseau :

```bash
# Sur le Mac récepteur, spécifiez aussi l'interface si nécessaire
AES67_INTERFACE=en0 ./scripts/test_aes67_reception.sh listen

# Ou avec l'adresse IP directement
AES67_INTERFACE=192.168.1.50 ./scripts/test_aes67_reception.sh listen
```

---

## 📞 Support

Si vous rencontrez toujours des problèmes :
1. Vérifiez que les deux machines sont sur le même réseau
2. Vérifiez les logs BUTT au démarrage
3. Testez avec `tcpdump` pour voir d'où partent les paquets
4. Vérifiez le pare-feu macOS

