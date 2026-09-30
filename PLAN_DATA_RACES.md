# Plan de corrections URGENT — Data races concurrence

**Dépend de:** URGENT 1/4 (Web API security), URGENT 2/4 (commits)  
**Date:** 30 septembre 2026

---

## 🔴 URGENT 3/4 : Corriger les data races

### Contexte

Le thread mongoose (Web API) modifie directement des variables partagées avec le thread audio :

**Problèmes identifiés:**

1. **`toggle_stereotool`** (web_api.cpp:451-481) écrit `st_stream.status` et `cfg.stereo_tool.enabled_*` depuis le thread web, lu par le mixer sans synchronisation
2. **`toggle_aes67`** (web_api.cpp:534-556) écrit `cfg.aes67.active` et appelle `aes67_output_enable/disable` depuis le thread web
3. **`get_status_json`** (web_api.cpp:167-335) lit des globales non protégées : `streaming`, `connected`, `recording`, `kbytes_sent`, `kbytes_written`, VU dB

---

## Solution 1/3 : Router toutes les commandes via queue (RECOMMANDÉ)

### Principe

**Ne jamais modifier l'état audio depuis le thread web.** Toutes les commandes passent par la queue headless/FLTK.

### Modifications à apporter

#### `src/web_api.cpp`

**1. Créer des callbacks pour toggle_stereotool (ligne ~84, après `update_aes67_ui_on_main_thread`)**

```cpp
struct toggle_st_params {
  bool is_stream;  // true = stream, false = rec
  int enable;      // 1 = enable, 0 = disable
};

static void toggle_stereotool_on_main_thread(void *userdata) {
  struct toggle_st_params *params = (struct toggle_st_params *)userdata;
  if (!params) return;
  
  bool is_stream = params->is_stream;
  int new_val = params->enable;
  
  if (is_stream) {
    cfg.stereo_tool.enabled_stream = new_val;
    if (new_val) {
      if (!st_stream.instance) {
        stereo_tool_create_instance(
            &st_stream, cfg.stereo_tool.license_key,
            cfg.audio.samplerate ? cfg.audio.samplerate : 48000, 2);
      }
      if (cfg.stereo_tool.preset_file_stream) {
        stereo_tool_load_preset(&st_stream, cfg.stereo_tool.preset_file_stream);
      }
      st_stream.status = STEREO_TOOL_ENABLED;
    } else {
      st_stream.status = STEREO_TOOL_DISABLED;
    }
  } else {
    cfg.stereo_tool.enabled_rec = new_val;
    if (new_val) {
      if (!st_record.instance) {
        stereo_tool_create_instance(
            &st_record, cfg.stereo_tool.license_key,
            cfg.audio.samplerate ? cfg.audio.samplerate : 48000, 2);
      }
      if (cfg.stereo_tool.preset_file_rec) {
        stereo_tool_load_preset(&st_record, cfg.stereo_tool.preset_file_rec);
      }
      st_record.status = STEREO_TOOL_ENABLED;
    } else {
      st_record.status = STEREO_TOOL_DISABLED;
    }
  }
  
  // Update GUI if needed
  if (!g_headless_mode && fl_g) {
    if (fl_g->check_stereo_tool_stream)
      fl_g->check_stereo_tool_stream->value(cfg.stereo_tool.enabled_stream);
    if (fl_g->check_stereo_tool_record)
      fl_g->check_stereo_tool_record->value(cfg.stereo_tool.enabled_rec);
  }
  
  free(params);
}

struct load_preset_params {
  bool is_stream;
  char full_path[1024];
};

static void load_preset_on_main_thread(void *userdata) {
  struct load_preset_params *params = (struct load_preset_params *)userdata;
  if (!params) return;
  
  if (params->is_stream) {
    if (cfg.stereo_tool.preset_file_stream)
      free(cfg.stereo_tool.preset_file_stream);
    cfg.stereo_tool.preset_file_stream = strdup(params->full_path);
    if (st_stream.instance) {
      stereo_tool_load_preset(&st_stream, params->full_path);
    }
  } else {
    if (cfg.stereo_tool.preset_file_rec)
      free(cfg.stereo_tool.preset_file_rec);
    cfg.stereo_tool.preset_file_rec = strdup(params->full_path);
    if (st_record.instance) {
      stereo_tool_load_preset(&st_record, params->full_path);
    }
  }
  
  free(params);
}

struct toggle_aes67_params {
  int enable;  // 1 = enable, 0 = disable
};

static void toggle_aes67_on_main_thread(void *userdata) {
  struct toggle_aes67_params *params = (struct toggle_aes67_params *)userdata;
  if (!params) return;
  
  cfg.aes67.active = params->enable;
  aes67_output_t *aes = aes67_output_get_global_instance();
  if (aes) {
    if (params->enable) {
      aes67_output_enable(aes);
    } else {
      aes67_output_disable(aes);
    }
  }
  
  // Update GUI if needed
  if (!g_headless_mode && fl_g && fl_g->check_aes67_enable) {
    fl_g->check_aes67_enable->value(cfg.aes67.active);
  }
  
  free(params);
}
```

**2. Modifier `handle_api_control` pour router via queue (ligne ~435-556)**

```cpp
  } else if (strcmp(cmd, "toggle_stereotool") == 0) {
    char target[32] = {0};
    char enable_str[16] = {0};
    mg_http_get_var(&hm->body, "target", target, sizeof(target));
    mg_http_get_var(&hm->body, "enable", enable_str, sizeof(enable_str));

    bool is_stream = (strcmp(target, "rec") != 0);
    int new_val;
    if (strlen(enable_str) > 0) {
      new_val = atoi(enable_str) ? 1 : 0;
    } else {
      new_val = is_stream ? !cfg.stereo_tool.enabled_stream
                          : !cfg.stereo_tool.enabled_rec;
    }

    // Allouer les paramètres (libérés par le callback)
    struct toggle_st_params *params = (struct toggle_st_params *)malloc(sizeof(*params));
    if (params) {
      params->is_stream = is_stream;
      params->enable = new_val;
      
      if (g_headless_mode)
        headless_inject_command(toggle_stereotool_on_main_thread, params);
      else
        Fl::awake(toggle_stereotool_on_main_thread, params);
      
      success = true;
    } else {
      success = false;
    }
    
  } else if (strcmp(cmd, "load_stereotool_preset") == 0) {
    char target[32] = {0};
    char preset[512] = {0};
    mg_http_get_var(&hm->body, "target", target, sizeof(target));
    mg_http_get_var(&hm->body, "preset", preset, sizeof(preset));

    if (strlen(preset) > 0) {
      bool is_stream = (strcmp(target, "rec") != 0);
      char full_path[1024];
      
      // Résolution du chemin (identique à avant)
      if (preset[0] == '/' || strstr(preset, ":\\") != NULL) {
        snprintf(full_path, sizeof(full_path), "%s", preset);
      } else {
        snprintf(full_path, sizeof(full_path), "presets/%s", preset);
        if (access(full_path, R_OK) != 0) {
          const char *home = getenv("HOME");
          if (home) {
            snprintf(full_path, sizeof(full_path), "%s/.butt/presets/%s", home, preset);
            if (access(full_path, R_OK) != 0) {
              snprintf(full_path, sizeof(full_path), "%s", preset);
            }
          }
        }
      }

      // Allouer les paramètres
      struct load_preset_params *params = (struct load_preset_params *)malloc(sizeof(*params));
      if (params) {
        params->is_stream = is_stream;
        snprintf(params->full_path, sizeof(params->full_path), "%s", full_path);
        
        if (g_headless_mode)
          headless_inject_command(load_preset_on_main_thread, params);
        else
          Fl::awake(load_preset_on_main_thread, params);
        
        success = true;
      } else {
        success = false;
      }
    } else {
      success = false;
    }
    
  } else if (strcmp(cmd, "toggle_aes67") == 0) {
    char enable_str[16] = {0};
    mg_http_get_var(&hm->body, "enable", enable_str, sizeof(enable_str));
    
    int new_val;
    if (strlen(enable_str) > 0) {
      new_val = atoi(enable_str) ? 1 : 0;
    } else {
      new_val = !cfg.aes67.active;
    }
    
    // Allouer les paramètres
    struct toggle_aes67_params *params = (struct toggle_aes67_params *)malloc(sizeof(*params));
    if (params) {
      params->enable = new_val;
      
      if (g_headless_mode)
        headless_inject_command(toggle_aes67_on_main_thread, params);
      else
        Fl::awake(toggle_aes67_on_main_thread, params);
      
      success = true;
    } else {
      success = false;
    }
```

---

## Solution 2/3 : Rendre pa_new_frames atomique

### Problème

`pa_new_frames` est déclaré `volatile bool` mais utilisé comme synchronisation entre threads.

**Localisation:**
- Déclaration : `src/port_audio.h:52`
- Écriture : `src/port_audio.cpp:706, 1051` (mixer thread)
- Lecture/reset : `src/port_audio.cpp:1597` (VU timer)

### Correction

#### `src/port_audio.h`

```cpp
// Remplacer ligne ~52
// OLD: extern volatile bool pa_new_frames;
// NEW:
#include "atom.h"
extern atom_int_t pa_new_frames_atom;
```

#### `src/port_audio.cpp`

```cpp
// Remplacer ligne ~90
// OLD: volatile bool pa_new_frames = 0;
// NEW:
atom_int_t pa_new_frames_atom;

// Init dans snd_init() (ligne ~172)
void snd_init(void) {
    atom_set_int(&pa_new_frames_atom, 0);
    // ... reste inchangé
}

// Remplacer ligne ~706 et 1051
// OLD: pa_new_frames = 1;
// NEW:
atom_set_int(&pa_new_frames_atom, 1);

// Remplacer ligne ~1597 (dans snd_update_vu)
// OLD: if (!pa_new_frames) return;
//      pa_new_frames = 0;
// NEW:
if (atom_get_int(&pa_new_frames_atom) == 0) return;
atom_set_int(&pa_new_frames_atom, 0);
```

---

## Solution 3/3 : get_status_json lecture atomique (OPTIONNEL)

### Problème

`get_status_json` lit des globales écrites par d'autres threads sans protection :
- `streaming`, `connected`, `recording` (bool, écrits par callbacks)
- `kbytes_sent`, `kbytes_written` (double, écrits par stream/rec threads)
- VU dB (float, écrits par timer VU)

### Impact réel

Sur x86-64 et ARM64, les lectures de `bool` et `double` alignés sont atomiques au niveau CPU. Le risque de torn read est **théorique** mais existe sur certaines architectures.

### Correction (si temps disponible)

#### Option A : Accepter le risque (RECOMMANDÉ pour release urgente)

Ajouter un commentaire dans `get_status_json` :

```cpp
static char *get_status_json(void) {
  // NOTE: This function reads global state from multiple threads without locks.
  // On x86-64/ARM64, reads of bool/int/double are atomic, so torn reads are
  // unlikely. For production-critical systems, consider adding a state snapshot
  // mutex or using atomics.
  
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "streaming", streaming);
  // ... reste identique
}
```

#### Option B : Mutex global état (si refactoring disponible)

```cpp
// src/butt.h
extern pthread_mutex_t g_state_mutex;

// src/butt.cpp
pthread_mutex_t g_state_mutex = PTHREAD_MUTEX_INITIALIZER;

// Wrapper toutes les écritures de streaming/connected/recording
void set_streaming_state(bool value) {
  pthread_mutex_lock(&g_state_mutex);
  streaming = value;
  pthread_mutex_unlock(&g_state_mutex);
}

// web_api.cpp:get_status_json
pthread_mutex_lock(&g_state_mutex);
bool streaming_snapshot = streaming;
bool connected_snapshot = connected;
bool recording_snapshot = recording;
pthread_mutex_unlock(&g_state_mutex);

cJSON_AddBoolToObject(root, "streaming", streaming_snapshot);
```

**⚠️ Cette option est lourde et nécessite de wrapper ~30 écritures.** À faire en refactoring moyen terme, pas pour URGENT.

---

## Résumé des modifications

### Fichiers à modifier

1. **`src/web_api.cpp`** :
   - Ajouter 3 structs params (toggle_st, load_preset, toggle_aes67)
   - Ajouter 3 callbacks `*_on_main_thread`
   - Modifier `handle_api_control` pour malloc params + inject
   - Total : ~150 lignes ajoutées

2. **`src/port_audio.h`** :
   - Remplacer `volatile bool pa_new_frames` par `atom_int_t pa_new_frames_atom`

3. **`src/port_audio.cpp`** :
   - Init `pa_new_frames_atom` dans `snd_init`
   - Remplacer 4 accès (2 writes, 2 reads)
   - Total : ~10 lignes modifiées

4. **`src/web_api.cpp` (optionnel)** :
   - Ajouter commentaire sur risque atomicité dans `get_status_json`

---

## Tests de validation

```bash
# 1. Compiler avec Address Sanitizer
make clean
CXXFLAGS="-fsanitize=thread -g" ./configure
make -j4

# 2. Lancer BUTT en headless
./src/butt -H &
PID=$!

# 3. Stress test : toggle StereoTool en boucle pendant streaming
TOKEN="<your_token>"

# Terminal 1 : streaming actif
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control

# Terminal 2 : toggle StereoTool en boucle (100 fois)
for i in {1..100}; do
  curl -H "Authorization: Bearer $TOKEN" \
       -d "command=toggle_stereotool&target=stream&enable=1" \
       http://localhost:8080/api/control
  sleep 0.1
  curl -H "Authorization: Bearer $TOKEN" \
       -d "command=toggle_stereotool&target=stream&enable=0" \
       http://localhost:8080/api/control
  sleep 0.1
  echo "Iteration $i"
done

# Terminal 3 : polling status en continu
while true; do
  curl -s -H "Authorization: Bearer $TOKEN" \
       http://localhost:8080/api/status | jq .stereo_tool
  sleep 0.5
done

# 4. Vérifier : aucune erreur ThreadSanitizer
kill $PID
cat /tmp/butt_tsan.log  # Si redirected stderr

# 5. Résultat attendu
# - Pas de "WARNING: ThreadSanitizer: data race"
# - Pas de crash/segfault
# - Status JSON cohérent (pas de valeurs corrompues)
```

---

## Estimation

- **Router toggles via queue:** 2 heures (code + test)
- **pa_new_frames atomique:** 30 min
- **Tests ThreadSanitizer:** 1 heure
- **Total:** ~3h30

---

## Prochaine étape

Après validation → URGENT 4/4 (migration timers complète).
