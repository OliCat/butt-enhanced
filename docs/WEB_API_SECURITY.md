# Sécurité de l'API web

## En bref

| D'où vient la requête | Accès |
|---|---|
| Ce poste (`localhost`) | libre |
| Un autre poste du réseau | code d'accès |
| Un autre site web, ouvert dans un navigateur | toujours refusé |

Ces règles protègent `/api/status`, `/api/control` et `/ws`. Les fichiers de
l'interface (HTML, JS, CSS) sont publics.

## Le code d'accès

BUTT le crée au premier démarrage dans `~/.butt_web_token`, lisible par le seul
utilisateur du Mac. Il reste le même d'un démarrage à l'autre et n'est jamais
écrit dans les journaux.

```bash
cat ~/.butt_web_token
```

L'interface le demande une fois par navigateur, puis le retient. Pour le changer,
supprimer le fichier et redémarrer BUTT, ou y écrire un code de 8 à 64 caractères
sans espace.

## Réglages (variables d'environnement)

| Variable | Effet |
|---|---|
| `BUTT_WEB_BIND` | adresse d'écoute : `127.0.0.1` par défaut, `0.0.0.0` pour le réseau |
| `BUTT_WEB_PORT` | port : 8080 par défaut |
| `BUTT_WEB_AUTH=1` | exiger le code partout, y compris sur ce poste |
| `BUTT_WEB_AUTH=0` | ne jamais exiger le code. À éviter |
| `BUTT_WEB_TOKEN` | imposer le code, sans utiliser le fichier |
| `BUTT_WEB_ALLOWED_HOSTS` | noms de domaine acceptés en plus, séparés par des virgules |

Sont acceptés d'office : les adresses IP, `localhost`, les noms sans point et les
noms en `.local`.

## Depuis un script

```bash
# Sur le Mac de régie
curl http://localhost:8080/api/status

# Depuis un autre poste
curl -H "Authorization: Bearer $CODE" http://mac-regie.local:8080/api/status
curl -H "Authorization: Bearer $CODE" -d command=start_streaming \
     http://mac-regie.local:8080/api/control
```

Un navigateur ne peut pas ajouter d'en-tête à un WebSocket : `/ws?token=CODE`.

## Limites

- Sans HTTPS, le code circule en clair sur le réseau local. Pour un accès depuis
  l'extérieur, passer par un VPN ou un proxy HTTPS.
- Derrière un proxy installé sur ce poste, celui-ci doit envoyer
  `X-Forwarded-For` (Caddy le fait d'office), sinon tout le monde semble local.
