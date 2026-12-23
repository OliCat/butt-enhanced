#ifndef WEB_AUTH_H
#define WEB_AUTH_H

// Contrôle d'accès de l'API web. En-tête seul : rien à ajouter au Makefile.
//
//  - Requête venant de CE poste : acceptée sans code.
//  - Requête venant du réseau   : code d'accès exigé.
//  - Requête émise par un autre site web, ou sous un nom d'hôte inattendu
//    (DNS rebinding) : toujours refusée, quel que soit le poste.
//
//  BUTT_WEB_AUTH=1            exiger le code partout, y compris sur ce poste
//  BUTT_WEB_AUTH=0            ne jamais exiger le code (réseau de confiance)
//  BUTT_WEB_TOKEN             imposer le code d'accès
//  BUTT_WEB_ALLOWED_HOSTS     noms d'hôte supplémentaires, séparés par ','

#include "mongoose.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define WEB_TOKEN_MIN_LEN 8
#define WEB_TOKEN_MAX_LEN 64

enum web_access_t {
  WEB_ACCESS_OK = 0,
  WEB_ACCESS_NEED_TOKEN, // 401
  WEB_ACCESS_FORBIDDEN   // 403
};

enum web_auth_mode_t { WEB_AUTH_REMOTE, WEB_AUTH_ALWAYS, WEB_AUTH_NEVER };

static web_auth_mode_t web_auth_mode(void) {
  const char *v = getenv("BUTT_WEB_AUTH");
  if (!v || v[0] == '\0')
    return WEB_AUTH_REMOTE;
  if (strcmp(v, "0") == 0 || strcasecmp(v, "false") == 0)
    return WEB_AUTH_NEVER;
  // Toute autre valeur : le choix le plus strict
  return WEB_AUTH_ALWAYS;
}

static bool web_token_is_valid(const char *t) {
  size_t len = strlen(t);
  if (len < WEB_TOKEN_MIN_LEN || len > WEB_TOKEN_MAX_LEN)
    return false;
  for (size_t i = 0; i < len; i++) {
    if (t[i] <= ' ' || t[i] > '~')
      return false;
  }
  return true;
}

// Code de 16 caractères sans ambiguïté (ni 0/o, ni 1/l/i) : xxxx-xxxx-xxxx-xxxx
static bool web_token_generate(char *out, size_t size) {
  static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789"; // 31
  unsigned char byte;
  size_t n = 0;
  if (size < 20)
    return false;
  int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0)
    return false;
  for (int i = 0; i < 16;) {
    if (read(fd, &byte, 1) != 1) {
      close(fd);
      return false;
    }
    if (byte >= 248) // 8 * 31 : évite tout biais
      continue;
    if (i > 0 && i % 4 == 0)
      out[n++] = '-';
    out[n++] = alphabet[byte % 31];
    i++;
  }
  close(fd);
  out[n] = '\0';
  return true;
}

// Charge le code depuis `path`, ou le crée. Il reste le même d'un démarrage à
// l'autre. Retourne false si aucun code n'est disponible.
static bool web_token_load_or_create(const char *path, char *out, size_t size) {
  char line[128] = {0};
  FILE *f = fopen(path, "r");
  if (f) {
    if (fgets(line, sizeof(line), f))
      line[strcspn(line, "\r\n")] = '\0';
    fclose(f);
    if (web_token_is_valid(line)) {
      chmod(path, 0600);
      snprintf(out, size, "%s", line);
      return true;
    }
  }
  if (!web_token_generate(out, size))
    return false;
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd >= 0) {
    fchmod(fd, 0600);
    ssize_t len = (ssize_t)strlen(out);
    if (write(fd, out, len) != len || write(fd, "\n", 1) != 1)
      fprintf(stderr, "Web API: could not write %s\n", path);
    close(fd);
  } else {
    fprintf(stderr, "Web API: could not create %s\n", path);
  }
  return true;
}

// Comparaison à durée constante
static bool web_token_equals(const char *expected, const char *given,
                             size_t given_len) {
  size_t len = strlen(expected);
  unsigned char diff = (len == given_len) ? 0 : 1;
  if (len == 0)
    return false;
  for (size_t i = 0; i < len; i++)
    diff |= (unsigned char)expected[i] ^
            (unsigned char)(i < given_len ? given[i] : 0);
  return diff == 0;
}

static bool web_addr_is_loopback(const struct mg_addr *a) {
  static const uint8_t v6[16] = {0, 0, 0, 0, 0, 0, 0, 0,
                                 0, 0, 0, 0, 0, 0, 0, 1};
  static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
  if (!a->is_ip6)
    return a->addr.ip[0] == 127;
  if (memcmp(a->addr.ip, v6, 16) == 0)
    return true;
  return memcmp(a->addr.ip, mapped, 12) == 0 && a->addr.ip[12] == 127;
}

// Une page malveillante peut faire pointer son propre nom vers 127.0.0.1.
// On n'accepte donc que les adresses IP, localhost, les noms locaux (sans
// point, ou en .local) et les noms explicitement autorisés.
static bool web_host_is_allowed(struct mg_str host) {
  char name[256];
  if (host.len == 0 || host.len >= sizeof(name))
    return false;
  memcpy(name, host.buf, host.len);
  name[host.len] = '\0';

  if (name[0] == '[')
    return strchr(name, ']') != NULL; // IPv6 littérale
  char *colon = strrchr(name, ':');
  if (colon)
    *colon = '\0';
  size_t len = strlen(name);
  if (len > 0 && name[len - 1] == '.')
    name[--len] = '\0';
  if (len == 0)
    return false;

  if (strchr(name, '.') == NULL)
    return true; // localhost, mac-studio...
  if (len > 6 && strcasecmp(name + len - 6, ".local") == 0)
    return true;

  int a, b, c, d;
  char extra;
  if (sscanf(name, "%3d.%3d.%3d.%3d%c", &a, &b, &c, &d, &extra) == 4)
    return true;

  const char *list = getenv("BUTT_WEB_ALLOWED_HOSTS");
  while (list && *list) {
    size_t n = strcspn(list, ",");
    if (n == len && strncasecmp(list, name, n) == 0)
      return true;
    list += n;
    if (*list == ',')
      list++;
  }
  return false;
}

// Un navigateur envoie toujours Origin pour un POST ou un WebSocket : il doit
// désigner cette interface elle-même. Absent = curl, script, ou simple GET.
static bool web_origin_is_allowed(struct mg_http_message *hm,
                                  struct mg_str host) {
  struct mg_str *site = mg_http_get_header(hm, "Sec-Fetch-Site");
  if (site && mg_strcasecmp(*site, mg_str("cross-site")) == 0)
    return false;
  struct mg_str *origin = mg_http_get_header(hm, "Origin");
  if (!origin)
    return true;
  for (size_t i = 0; i + 3 <= origin->len; i++) {
    if (memcmp(origin->buf + i, "://", 3) == 0) {
      struct mg_str o = mg_str_n(origin->buf + i + 3, origin->len - i - 3);
      return mg_strcasecmp(o, host) == 0;
    }
  }
  return false; // "null" ou illisible
}

static web_access_t web_check_access(struct mg_connection *c,
                                     struct mg_http_message *hm,
                                     const char *token) {
  struct mg_str *host = mg_http_get_header(hm, "Host");
  if (!host || !web_host_is_allowed(*host) || !web_origin_is_allowed(hm, *host))
    return WEB_ACCESS_FORBIDDEN;

  web_auth_mode_t mode = web_auth_mode();
  if (mode == WEB_AUTH_NEVER)
    return WEB_ACCESS_OK;
  // Derrière un proxy local, tout le monde semble venir de ce poste
  bool proxied = mg_http_get_header(hm, "X-Forwarded-For") != NULL ||
                 mg_http_get_header(hm, "Forwarded") != NULL;
  if (mode == WEB_AUTH_REMOTE && !proxied && web_addr_is_loopback(&c->rem))
    return WEB_ACCESS_OK;

  struct mg_str *auth = mg_http_get_header(hm, "Authorization");
  if (auth && auth->len > 7 && strncasecmp(auth->buf, "Bearer ", 7) == 0 &&
      web_token_equals(token, auth->buf + 7, auth->len - 7))
    return WEB_ACCESS_OK;

  // WebSocket : un navigateur ne peut pas y ajouter d'en-tête
  char param[WEB_TOKEN_MAX_LEN * 3 + 1] = {0};
  if (mg_http_get_var(&hm->query, "token", param, sizeof(param)) > 0 &&
      web_token_equals(token, param, strlen(param)))
    return WEB_ACCESS_OK;

  return WEB_ACCESS_NEED_TOKEN;
}

#endif // WEB_AUTH_H
