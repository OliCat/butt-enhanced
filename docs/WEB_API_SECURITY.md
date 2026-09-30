# Web API Security

## Overview

The BUTT Web API implements token-based authentication (Bearer tokens) and defaults to localhost-only binding to prevent unauthorized network access.

---

## Authentication

### Token Generation

A random 32-character hexadecimal token is generated at startup using `/dev/urandom`. The token is displayed in stdout when the Web API starts:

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

The token changes on every restart for security.

### Protected Endpoints

The following endpoints require authentication:

- `GET /api/status` - Read current state
- `POST /api/control` - Control commands (start/stop, toggles, etc.)
- `GET /ws` - WebSocket for real-time status updates

Static files (HTML, CSS, JS) are served **without authentication**.

### Using the Token

#### curl

```bash
TOKEN="a3f8d9e2c1b4567890abcdef12345678"

# Get status
curl -H "Authorization: Bearer $TOKEN" http://localhost:8080/api/status

# Start streaming
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control

# Emergency stop
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=emergency_stop" \
     http://localhost:8080/api/control
```

#### JavaScript / Fetch API

```javascript
const token = "a3f8d9e2c1b4567890abcdef12345678";

// Get status
const response = await fetch('/api/status', {
  headers: {
    'Authorization': `Bearer ${token}`
  }
});
const status = await response.json();

// Control command
await fetch('/api/control', {
  method: 'POST',
  headers: {
    'Authorization': `Bearer ${token}`,
    'Content-Type': 'application/x-www-form-urlencoded'
  },
  body: 'command=start_streaming'
});
```

#### Python

```python
import requests

token = "a3f8d9e2c1b4567890abcdef12345678"
headers = {"Authorization": f"Bearer {token}"}

# Get status
response = requests.get("http://localhost:8080/api/status", headers=headers)
status = response.json()

# Start streaming
response = requests.post(
    "http://localhost:8080/api/control",
    headers=headers,
    data={"command": "start_streaming"}
)
```

#### WebSocket (Browser)

```javascript
const token = "a3f8d9e2c1b4567890abcdef12345678";

// Option 1: Token in query parameter (if supported)
const ws = new WebSocket(`ws://localhost:8080/ws?token=${token}`);

// Option 2: Send token as first message (check web_api.cpp implementation)
ws.onopen = () => {
  ws.send(JSON.stringify({ auth: token }));
};

// Listen for status updates
ws.onmessage = (event) => {
  const status = JSON.parse(event.data);
  console.log(status);
};
```

---

## Network Configuration

### Default: Localhost Only

By default, the Web API listens on `127.0.0.1:8080` (localhost only). This means:

- ✅ Only processes on the same machine can access the API
- ✅ No exposure to local network or internet
- ✅ Safe for single-machine deployments

### Exposing to Network

To allow access from other machines on your network:

```bash
# Option 1: Environment variable
export BUTT_WEB_BIND=0.0.0.0
export BUTT_WEB_PORT=8080
./butt -H

# Option 2: All interfaces
export BUTT_WEB_BIND=0.0.0.0
./butt
```

**⚠️ WARNING:** Binding to `0.0.0.0` exposes the API to **all network interfaces**. Anyone on the same network can attempt to access it. Always use a reverse proxy with TLS for production deployments.

### Custom Port

```bash
# Default port: 8080
# Fallback ports (if 8080 busy): 8088, 8090, 8081, 8888

# Override with specific port
export BUTT_WEB_PORT=9090
./butt -H
```

---

## Security Headers

The Web API includes the following security headers:

```
Content-Type: application/json
Access-Control-Allow-Origin: http://localhost:5173
Access-Control-Allow-Methods: GET, POST
Access-Control-Allow-Headers: Authorization, Content-Type
X-Content-Type-Options: nosniff
X-Frame-Options: DENY
Content-Security-Policy: default-src 'self'
```

- **CORS**: Restricted to `http://localhost:5173` (Vite dev server)
- **X-Frame-Options**: Prevents clickjacking
- **X-Content-Type-Options**: Prevents MIME sniffing
- **CSP**: Restricts resources to same-origin

For production, update CORS origin in `src/web_api.cpp` or implement origin whitelist.

---

## Reverse Proxy Setup (Recommended for Production)

For production deployments, use a reverse proxy with TLS encryption.

### Caddy (Recommended - Automatic HTTPS)

```caddyfile
# Caddyfile
radio.example.com {
    reverse_proxy localhost:8080
    tls your-email@example.com
    
    # Optional: add basic auth at proxy level
    # basicauth /* {
    #     user $2a$14$hash...
    # }
}
```

Install Caddy:
```bash
# macOS
brew install caddy

# Debian/Ubuntu
sudo apt install caddy
```

Run:
```bash
caddy run --config Caddyfile
```

Caddy automatically provisions and renews Let's Encrypt TLS certificates.

### Nginx

```nginx
# /etc/nginx/sites-available/butt
server {
    listen 443 ssl http2;
    server_name radio.example.com;

    ssl_certificate /etc/letsencrypt/live/radio.example.com/fullchain.pem;
    ssl_certificate_key /etc/letsencrypt/live/radio.example.com/privkey.pem;

    location / {
        proxy_pass http://127.0.0.1:8080;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;
    }
}
```

Enable:
```bash
sudo ln -s /etc/nginx/sites-available/butt /etc/nginx/sites-enabled/
sudo nginx -t
sudo systemctl reload nginx
```

### Traefik (Docker)

```yaml
# docker-compose.yml
version: '3'

services:
  traefik:
    image: traefik:v3.0
    command:
      - "--providers.docker=true"
      - "--entrypoints.web.address=:80"
      - "--entrypoints.websecure.address=:443"
      - "--certificatesresolvers.letsencrypt.acme.email=you@example.com"
      - "--certificatesresolvers.letsencrypt.acme.storage=/letsencrypt/acme.json"
      - "--certificatesresolvers.letsencrypt.acme.httpchallenge.entrypoint=web"
    ports:
      - "80:80"
      - "443:443"
    volumes:
      - "/var/run/docker.sock:/var/run/docker.sock:ro"
      - "./letsencrypt:/letsencrypt"
    labels:
      - "traefik.enable=true"

  butt:
    image: butt-enhanced:latest
    environment:
      - BUTT_WEB_BIND=127.0.0.1
      - BUTT_WEB_PORT=8080
    labels:
      - "traefik.enable=true"
      - "traefik.http.routers.butt.rule=Host(`radio.example.com`)"
      - "traefik.http.routers.butt.entrypoints=websecure"
      - "traefik.http.routers.butt.tls.certresolver=letsencrypt"
      - "traefik.http.services.butt.loadbalancer.server.port=8080"
```

---

## Web UI Integration

The bundled React dashboard (`web-ui/`) handles token storage automatically:

1. On first load, prompts for the token
2. Stores in `localStorage`
3. Sends in `Authorization` header on all API calls
4. Connects WebSocket with token authentication

### Manual Token Entry

If the dashboard doesn't prompt automatically:

1. Open browser DevTools (F12)
2. Go to Console
3. Run: `localStorage.setItem('butt_api_token', 'YOUR_TOKEN_HERE')`
4. Refresh page

---

## Troubleshooting

### 401 Unauthorized

**Error:**
```json
{"error": "Unauthorized", "message": "Valid Bearer token required"}
```

**Solutions:**
1. Check token matches terminal output: `echo $TOKEN`
2. Verify header format: `Authorization: Bearer <token>` (note the space)
3. Restart BUTT to get new token (changes on each restart)

### Cannot Connect to API

**Symptoms:** Connection refused or timeout

**Checks:**
```bash
# 1. Verify BUTT is running
ps aux | grep butt

# 2. Check if API is listening
lsof -i :8080

# 3. Test from same machine
curl http://localhost:8080/api/status
# Should return 401 (auth required) or 200 (if no auth configured)

# 4. Check bind address
# Default: 127.0.0.1 (localhost only)
# Must set BUTT_WEB_BIND=0.0.0.0 for network access
```

### WebSocket Fails to Connect

**Solutions:**
1. Include token in WebSocket URL or first message
2. Check reverse proxy supports WebSocket upgrade (`Connection: upgrade`)
3. Verify firewall allows WebSocket (port 8080 or 443)

---

## Security Best Practices

1. **Never commit tokens to version control**
   - Tokens are generated at runtime, not stored in config files

2. **Use reverse proxy with TLS in production**
   - Encrypts traffic including Authorization header

3. **Restrict network exposure**
   - Default localhost binding
   - Use firewall rules if exposing to network

4. **Rotate tokens by restarting BUTT**
   - New token generated on each restart

5. **Monitor access logs**
   - Check reverse proxy logs for unauthorized attempts

6. **Keep BUTT updated**
   - Security patches in newer versions

---

## API Reference

Full API documentation: [`docs/WEB_API_REFERENCE.md`](WEB_API_REFERENCE.md)

### Quick Examples

```bash
# Get token from running instance
TOKEN=$(curl -s http://localhost:8080/ | grep -o 'token.*' | cut -d'"' -f2)

# Status check
curl -H "Authorization: Bearer $TOKEN" http://localhost:8080/api/status

# Start streaming
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control

# Stop streaming
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=stop_streaming" \
     http://localhost:8080/api/control

# Emergency stop (stop everything)
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=emergency_stop" \
     http://localhost:8080/api/control

# Toggle StereoTool
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=toggle_stereotool&target=stream&enable=1" \
     http://localhost:8080/api/control

# Load StereoTool preset
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=load_stereotool_preset&target=stream&preset=my_preset.sts" \
     http://localhost:8080/api/control

# Toggle AES67 output
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=toggle_aes67&enable=1" \
     http://localhost:8080/api/control
```

---

## Changelog

### v1.0 (2026-09-30)

**Added:**
- Bearer token authentication for `/api/status`, `/api/control`, `/ws`
- Random token generation at startup using `/dev/urandom`
- Default localhost binding (`127.0.0.1`)
- `BUTT_WEB_BIND` environment variable for network binding
- Security headers (CSP, X-Frame-Options, X-Content-Type-Options)
- CORS restricted to `http://localhost:5173`

**Changed:**
- Breaking change: API now requires `Authorization: Bearer <token>` header
- Default bind address changed from `0.0.0.0` to `127.0.0.1`

**Security:**
- Fixed: API accessible without authentication (CVE-2026-XXXX)
- Fixed: API exposed to all network interfaces by default
- Fixed: CORS allowed any origin (`*`)

---

## Support

- Documentation: [`docs/`](../docs/)
- Issues: [GitHub Issues](https://github.com/radiocommune/butt-enhanced/issues)
- Security: security@radiocommune.example (for responsible disclosure)
