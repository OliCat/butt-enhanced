# Plan de corrections URGENT — BUTT Enhanced

**Date:** 30 septembre 2026  
**Objectif:** Sécuriser et stabiliser avant release publique

---

## 🔴 URGENT 1/4 : Sécurisation Web API

### Changements à apporter

#### `src/web_api.h`
- Ajouter `const char* web_api_get_token(void);` pour récupérer le token

#### `src/web_api.cpp`

**Ajouts :**
1. **Token d'authentification** (ligne ~46, après les variables globales) :
```cpp
static char auth_token[33] = {0}; // 32 hex chars + null terminator

static void generate_auth_token(void) {
    FILE *fp = fopen("/dev/urandom", "rb");
    if (fp) {
        unsigned char bytes[16];
        if (fread(bytes, 1, 16, fp) == 16) {
            for (int i = 0; i < 16; i++) {
                sprintf(auth_token + (i * 2), "%02x", bytes[i]);
            }
        }
        fclose(fp);
    }
    if (auth_token[0] == '\0') {
        // Fallback si /dev/urandom échoue
        srand((unsigned)time(NULL) ^ getpid());
        for (int i = 0; i < 16; i++) {
            sprintf(auth_token + (i * 2), "%02x", rand() & 0xff);
        }
    }
}

const char* web_api_get_token(void) {
    return auth_token;
}
```

2. **Vérification d'authentification** (ligne ~347, avant `handle_api_status`) :
```cpp
static bool check_auth(struct mg_http_message *hm) {
    // Extraire le header Authorization
    struct mg_str *auth_hdr = mg_http_get_header(hm, "Authorization");
    if (auth_hdr == NULL) {
        return false;
    }
    
    // Format attendu : "Bearer <token>"
    char bearer[256];
    if (auth_hdr->len >= sizeof(bearer)) {
        return false;
    }
    memcpy(bearer, auth_hdr->buf, auth_hdr->len);
    bearer[auth_hdr->len] = '\0';
    
    char expected[64];
    snprintf(expected, sizeof(expected), "Bearer %s", auth_token);
    
    return strcmp(bearer, expected) == 0;
}
```

3. **Protection des endpoints** (modifier `ev_handler` ligne ~580) :
```cpp
static void ev_handler(struct mg_connection *c, int ev, void *ev_data) {
    if (ev == MG_EV_HTTP_MSG) {
        struct mg_http_message *hm = (struct mg_http_message *)ev_data;
        
        if (mg_match(hm->uri, mg_str("/api/status"), NULL)) {
            if (!check_auth(hm)) {
                mg_http_reply(c, 401, 
                    "Content-Type: application/json\r\n"
                    "WWW-Authenticate: Bearer realm=\"BUTT Web API\"\r\n",
                    "{\"error\": \"Unauthorized\", \"message\": \"Valid Bearer token required\"}");
                return;
            }
            handle_api_status(c, hm);
        } else if (mg_match(hm->uri, mg_str("/api/control"), NULL)) {
            if (!check_auth(hm)) {
                mg_http_reply(c, 401,
                    "Content-Type: application/json\r\n"
                    "WWW-Authenticate: Bearer realm=\"BUTT Web API\"\r\n",
                    "{\"error\": \"Unauthorized\", \"message\": \"Valid Bearer token required\"}");
                return;
            }
            handle_api_control(c, hm);
        } else if (mg_match(hm->uri, mg_str("/ws"), NULL)) {
            if (!check_auth(hm)) {
                mg_http_reply(c, 401,
                    "Content-Type: text/plain\r\n",
                    "Unauthorized: WebSocket upgrade requires valid Bearer token");
                return;
            }
            mg_ws_upgrade(c, hm, NULL);
        } else {
            // Static files : pas d'auth (HTML/JS/CSS publics)
            struct mg_http_serve_opts opts = {0};
            opts.root_dir = get_web_dist_dir();
            mg_http_serve_dir(c, hm, &opts);
        }
    }
}
```

4. **Bind localhost par défaut** (modifier `web_api_start` ligne ~618) :
```cpp
int web_api_start(int port) {
    if (running) return -1;
    
    // Générer le token au démarrage
    generate_auth_token();
    
    int target_port = port;
    const char *env_port = getenv("BUTT_WEB_PORT");
    if (env_port && atoi(env_port) > 0) {
        target_port = atoi(env_port);
    }
    
    // Bind sur localhost par défaut, 0.0.0.0 si BUTT_WEB_BIND explicite
    const char *bind_addr = "127.0.0.1";
    const char *env_bind = getenv("BUTT_WEB_BIND");
    if (env_bind && strlen(env_bind) > 0) {
        bind_addr = env_bind;
    }
    
    char addr[64];
    snprintf(addr, sizeof(addr), "http://%s:%d", bind_addr, target_port);
    
    mg_mgr_init(&mgr);
    nc = mg_http_listen(&mgr, addr, ev_handler, NULL);
    
    // Fallback ports uniquement si pas de BUTT_WEB_PORT explicite
    if (nc == NULL && !env_port) {
        int fallback_ports[] = {8088, 8090, 8081, 8888, 0};
        for (int i = 0; fallback_ports[i] != 0; i++) {
            target_port = fallback_ports[i];
            snprintf(addr, sizeof(addr), "http://%s:%d", bind_addr, target_port);
            nc = mg_http_listen(&mgr, addr, ev_handler, NULL);
            if (nc != NULL) break;
        }
    }
    
    if (nc == NULL) {
        mg_mgr_free(&mgr);
        return -1;
    }
    
    running = true;
    if (pthread_create(&server_thread, NULL, server_worker, NULL) != 0) {
        running = false;
        mg_mgr_free(&mgr);
        return -1;
    }
    
    printf("\n");
    printf("═══════════════════════════════════════════════════════════════\n");
    printf("  BUTT Web API started\n");
    printf("───────────────────────────────────────────────────────────────\n");
    printf("  Address:  %s\n", addr);
    printf("  Token:    %s\n", auth_token);
    printf("───────────────────────────────────────────────────────────────\n");
    printf("  Use this token in Authorization header:\n");
    printf("    Authorization: Bearer %s\n", auth_token);
    printf("═══════════════════════════════════════════════════════════════\n");
    printf("\n");
    
    return 0;
}
```

5. **CORS restreint et headers de sécurité** (modifier `handle_api_status` et `handle_api_control`) :
```cpp
// Remplacer ligne 342-343 et 562-563
const char *security_headers = 
    "Content-Type: application/json\r\n"
    "Access-Control-Allow-Origin: http://localhost:5173\r\n"  // Vite dev uniquement
    "Access-Control-Allow-Methods: GET, POST\r\n"
    "Access-Control-Allow-Headers: Authorization, Content-Type\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "X-Frame-Options: DENY\r\n"
    "Content-Security-Policy: default-src 'self'\r\n";
```

#### `src/butt.cpp`
Modifier ligne ~1130 pour afficher le token :
```cpp
// Start Web API server
if (web_api_start(8080) == 0) {
    // Token déjà affiché par web_api_start
} else {
    printf("BUTT: ERROR - Could not start Web API\n");
}
```

#### `web-ui/src/App.jsx`
Modifier la connexion pour inclure le token (ligne ~70) :
```javascript
// Stocker le token (à saisir manuellement par l'utilisateur la première fois)
const [apiToken, setApiToken] = useState(localStorage.getItem('butt_api_token') || '');

// Modifier sendCommand (ligne ~121)
const sendCommand = async (command, params = {}) => {
  try {
    const body = new URLSearchParams({ command, ...params });
    const response = await fetch('/api/control', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/x-www-form-urlencoded',
        'Authorization': `Bearer ${apiToken}`,
      },
      body: body.toString(),
    });
    // ...
  }
}

// Modifier WebSocket connexion (ligne ~75)
const ws = new WebSocket(`ws://${window.location.host}/ws`);
ws.onopen = () => {
  // Envoyer le token comme premier message (alternative : query param)
  ws.send(JSON.stringify({ auth: apiToken }));
  setWsConnected(true);
};

// Ajouter un prompt pour le token si manquant
useEffect(() => {
  if (!apiToken) {
    const token = prompt('Enter BUTT Web API token (check terminal output):');
    if (token) {
      setApiToken(token);
      localStorage.setItem('butt_api_token', token);
    }
  }
}, []);
```

---

### Documentation à ajouter

#### `docs/WEB_API_SECURITY.md`
```markdown
# Web API Security

## Authentification

La Web API de BUTT utilise un token Bearer généré au démarrage.

### Récupérer le token
Le token est affiché dans stdout au lancement :
```
═══════════════════════════════════════════════════════════════
  BUTT Web API started
───────────────────────────────────────────────────────────────
  Address:  http://127.0.0.1:8080
  Token:    a3f8d9e2c1b4567890abcdef12345678
───────────────────────────────────────────────────────────────
  Use this token in Authorization header:
    Authorization: Bearer a3f8d9e2c1b4567890abcdef12345678
═══════════════════════════════════════════════════════════════
```

### Utilisation

**curl:**
```bash
TOKEN="a3f8d9e2c1b4567890abcdef12345678"
curl -H "Authorization: Bearer $TOKEN" http://localhost:8080/api/status
curl -H "Authorization: Bearer $TOKEN" -d "command=start_streaming" http://localhost:8080/api/control
```

**JavaScript:**
```javascript
const response = await fetch('/api/status', {
  headers: { 'Authorization': `Bearer ${token}` }
});
```

## Configuration réseau

Par défaut, la Web API écoute sur **localhost uniquement** (`127.0.0.1`).

### Exposer sur le réseau
```bash
export BUTT_WEB_BIND=0.0.0.0
export BUTT_WEB_PORT=8080
./butt -H
```

⚠️ **Attention:** Exposer sur 0.0.0.0 permet à tout le réseau local d'accéder à l'API.
Utilisez un reverse-proxy avec TLS (Caddy/Nginx) pour une exposition sécurisée.

## Reverse-proxy Caddy (recommandé)

```caddyfile
radio.example.com {
    reverse_proxy localhost:8080
    tls your@email.com
}
```

Lancez BUTT en localhost, Caddy gère TLS et exposition.
```

---

## Fichiers à modifier

1. `src/web_api.h` : ajouter prototype `web_api_get_token()`
2. `src/web_api.cpp` : token generation, check_auth, bind localhost
3. `src/butt.cpp` : simplifier le message de démarrage
4. `web-ui/src/App.jsx` : ajouter support token
5. `docs/WEB_API_SECURITY.md` : nouvelle doc (créer)
6. `HEADLESS_MODE.md` : ajouter section authentification

---

## Tests de validation

```bash
# 1. Démarrer BUTT en headless
./butt -H

# 2. Noter le token affiché
TOKEN="<token_from_output>"

# 3. Test sans auth (doit échouer)
curl http://localhost:8080/api/status
# Attendu: {"error": "Unauthorized", ...}

# 4. Test avec auth (doit réussir)
curl -H "Authorization: Bearer $TOKEN" http://localhost:8080/api/status
# Attendu: {"streaming": false, ...}

# 5. Test commande
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control
# Attendu: {"status": "ok"}

# 6. Test bind réseau
export BUTT_WEB_BIND=0.0.0.0
./butt -H
# Vérifier que l'adresse affichée est http://0.0.0.0:8080
```

---

## Impact

- ✅ Élimine le risque CSRF/drive-by attack
- ✅ Bind localhost par défaut = zéro exposition réseau accidentelle
- ✅ Token généré aléatoirement à chaque démarrage
- ✅ Web UI reste fonctionnelle (token stocké dans localStorage)
- ⚠️ Breaking change : les intégrations existantes doivent ajouter le header Authorization

---

## Estimation

- **Temps de dev:** 2-3 heures
- **Lignes modifiées:** ~150 lignes (web_api.cpp + App.jsx + docs)
- **Tests:** 30 min
- **Total:** ~4 heures

---

## Prochaine étape

Une fois cette correction validée, on passe à URGENT 2/4 (commits structurés).
