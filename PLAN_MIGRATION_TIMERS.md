# Plan de corrections URGENT — Migration timers complète

**Dépend de:** URGENT 1/4, 2/4, 3/4  
**Date:** 30 septembre 2026

---

## 🔴 URGENT 4/4 : Terminer migration timers signal/silence

### Contexte

**Problème:** Plusieurs timers se réenregistrent via `Fl::add_timeout`/`Fl::repeat_timeout` dans leurs callbacks, alors qu'ils sont initialement enregistrés via `butt_add_timeout` au démarrage.

**Impact en mode headless:**
- Les timers disparaissent de la boucle headless après le **premier tir**
- Détection signal/silence inactive → pas d'indication "Signal lost"
- Mise à jour des métadonnées inopérante

---

## Timers problématiques identifiés

### Analyse du code

**Fichier:** `src/FLTK/fl_timer_funcs.cpp`

| Timer | Ligne lancement | Ligne réenregistrement | État migration |
|---|---|---|---|
| `stream_signal_timer` | butt.cpp:1064 ✅ | **853, 876, 882** ❌ | ⚠️ Incomplet |
| `record_signal_timer` | butt.cpp:1070 ✅ | **906, 912, 938, 944, 968** ❌ | ⚠️ Incomplet |
| `update_song` | - | **1139, 1173, 1214** ❌ | ❌ Non migré |
| `songfile_timer` | - | **1179** ❌ | ❌ Non migré |
| `song_url_timer` | - | **1238** ❌ | ❌ Non migré |
| `app_timer` | - | **1268** ❌ | ❌ Non migré |
| `wait_for_radioco_timer` | - | **1016** ❌ | ❌ Non migré |

**Total à corriger:** 15 occurrences de `Fl::add_timeout` / `Fl::repeat_timeout`

---

## Corrections détaillées

### `src/FLTK/fl_timer_funcs.cpp`

#### 1. stream_signal_timer (lignes 853-882)

**Code actuel:**
```cpp
// Ligne 853
Fl::repeat_timeout(cfg.main.signal_threshold, &stream_signal_timer);

// Ligne 876
Fl::add_timeout(cfg.main.signal_threshold, &stream_signal_timer);

// Ligne 882
Fl::add_timeout(cfg.main.signal_threshold, &stream_signal_timer);
```

**Correction:**
```cpp
// Ligne 853
butt_repeat_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);

// Ligne 876
butt_add_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);

// Ligne 882
butt_add_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);
```

**Contexte complet (lignes 838-890):**
```cpp
void stream_signal_timer(void *) {
  static int value = 0;
  int reset = 0;

  if ((snd_get_vu_left() == 0) && (snd_get_vu_right() == 0)) {
    value++;
    if (value >= cfg.main.signal_threshold) {
      if (connected) {
        snprintf(info_buf, sizeof(info_buf), 
                 _("Streaming signal lost!\nReconnecting in %d seconds"), 
                 cfg.main.silence_threshold);
        print_info(info_buf, 1);
      }
      butt_repeat_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);  // ✅
      reset = 1;
    }
  }

  // ...

  if ((reset == 0) && (try_to_connect == STREAM_TIME_SIGNAL)) {
    // ...
    if (connected) {
      snprintf(info_buf, sizeof(info_buf), _("Streaming signal found"));
      print_info(info_buf, 0);
    }
    butt_add_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);  // ✅
    return;
  }

  if (reset == 0) {
    butt_add_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);  // ✅
  }
}
```

---

#### 2. record_signal_timer (lignes 906-968)

**Code actuel:**
```cpp
// Ligne 906
Fl::repeat_timeout(cfg.main.signal_threshold, &record_signal_timer);

// Ligne 912
Fl::add_timeout(cfg.main.signal_threshold, &record_signal_timer);

// Ligne 938
Fl::repeat_timeout(cfg.main.signal_threshold, &record_signal_timer);

// Ligne 944
Fl::add_timeout(cfg.main.signal_threshold, &record_signal_timer);

// Ligne 968
Fl::add_timeout(cfg.main.signal_threshold, &record_signal_timer);
```

**Correction:**
```cpp
// Remplacer toutes les 5 occurrences par :
butt_repeat_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);  // lignes 906, 938
butt_add_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);     // lignes 912, 944, 968
```

---

#### 3. update_song (lignes 1139, 1173, 1214)

**Code actuel:**
```cpp
// Ligne 1139
Fl::add_timeout(0.1, &update_song);

// Ligne 1173
Fl::add_timeout(0.1, &update_song);

// Ligne 1214 (appel depuis songfile_timer)
Fl::awake(update_song_on_main_thread, (void *)(intptr_t)next_id);
```

**Problème additionnel:** `update_song` est appelé via `Fl::awake` depuis `songfile_timer` (ligne 1214), mais lui-même se réenregistre via `Fl::add_timeout`.

**Correction:**
```cpp
// Ligne 1139
butt_add_timeout(0.1, update_song, NULL);

// Ligne 1173
butt_add_timeout(0.1, update_song, NULL);

// Ligne 1214 : remplacer Fl::awake par injection headless
if (g_headless_mode)
  headless_inject_command(update_song_on_main_thread, (void *)(intptr_t)next_id);
else
  Fl::awake(update_song_on_main_thread, (void *)(intptr_t)next_id);
```

**Note:** `update_song` fait aussi des `Fl::add_timeout` internes (lignes 1139, 1173). Tous à migrer.

---

#### 4. songfile_timer (ligne 1179)

**Code actuel:**
```cpp
// Ligne 1179
Fl::repeat_timeout(1.0, &songfile_timer);
```

**Correction:**
```cpp
butt_repeat_timeout(1.0, songfile_timer, NULL);
```

**Lancement initial:** Chercher où ce timer est initialement lancé.

```bash
grep -n "songfile_timer" src/FLTK/fl_timer_funcs.cpp | grep -v "void songfile_timer"
```

**Résultat attendu:** Probablement lancé dans `butt.cpp` ou à la première activation de la fonctionnalité song. **Si non lancé au démarrage, vérifier le premier lancement.**

---

#### 5. song_url_timer (ligne 1238)

**Code actuel:**
```cpp
// Ligne 1238
Fl::repeat_timeout(5, &song_url_timer);
```

**Correction:**
```cpp
butt_repeat_timeout(5, song_url_timer, NULL);
```

---

#### 6. app_timer (ligne 1268)

**Code actuel:**
```cpp
// Ligne 1268
Fl::repeat_timeout(5, &app_timer);
```

**Correction:**
```cpp
butt_repeat_timeout(5, app_timer, NULL);
```

---

#### 7. wait_for_radioco_timer (ligne 1016)

**Code actuel:**
```cpp
// Ligne 1016
Fl::add_timeout(1.0, &wait_for_radioco_timer);
```

**Correction:**
```cpp
butt_add_timeout(1.0, wait_for_radioco_timer, NULL);
```

---

## Vérification exhaustive

### Commande de recherche

```bash
cd /Users/ogrieco/stereoTool_testSDK/butt-enhanced

# Chercher TOUS les Fl::add_timeout et Fl::repeat_timeout dans fl_timer_funcs.cpp
grep -n "Fl::add_timeout\|Fl::repeat_timeout" src/FLTK/fl_timer_funcs.cpp

# Résultat attendu APRÈS corrections : 0 occurrences
# (tous migrés vers butt_add_timeout / butt_repeat_timeout)
```

### Vérification croisée des timers

```bash
# Lister tous les timers définis
grep -n "^void.*_timer(" src/FLTK/fl_timer_funcs.cpp

# Pour chaque timer, vérifier :
# 1. Déclaration du callback (void timer_name(void*))
# 2. Tous les réenregistrements utilisent butt_*_timeout
# 3. Le lancement initial est dans butt.cpp ou au premier usage
```

---

## Tests de validation

### Test 1 : Détection signal en headless

```bash
# 1. Configurer un threshold court (5 secondes)
# Éditer ~/.buttrc :
#   signal_threshold = 5

# 2. Lancer en headless
./butt -H &
PID=$!

# 3. Démarrer le streaming
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control

# 4. Simuler perte de signal : débrancher la carte son ou mute l'entrée

# 5. Attendre 6 secondes et vérifier le log stdout
# Attendu : "Streaming signal lost! Reconnecting in X seconds"

# 6. Rebrancher / unmute

# 7. Attendre 6 secondes et vérifier
# Attendu : "Streaming signal found"

# 8. Cleanup
kill $PID
```

### Test 2 : Song metadata update

```bash
# 1. Configurer song updates
# ~/.buttrc :
#   song_update = 1
#   song_path = /tmp/current_song.txt

# 2. Écrire le fichier initial
echo "Test Song 1" > /tmp/current_song.txt

# 3. Lancer en headless
./butt -H &
PID=$!

# 4. Démarrer streaming
curl -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control

# 5. Modifier le fichier après 10 secondes
sleep 10
echo "Test Song 2" > /tmp/current_song.txt

# 6. Vérifier que le metadata du stream a été mis à jour
# (check via icecast admin ou curl sur le mount)

kill $PID
```

### Test 3 : Timer périodique complet

```bash
# Script de test exhaustif
cat > test_timers_headless.sh << 'EOF'
#!/bin/bash
set -e

TOKEN="$1"
if [ -z "$TOKEN" ]; then
  echo "Usage: $0 <api_token>"
  exit 1
fi

echo "Starting BUTT in headless mode..."
./butt -H > /tmp/butt_headless.log 2>&1 &
PID=$!
sleep 2

echo "Testing stream signal timer..."
curl -s -H "Authorization: Bearer $TOKEN" \
     -d "command=start_streaming" \
     http://localhost:8080/api/control

echo "Waiting 30 seconds for signal detection cycles..."
for i in {1..30}; do
  echo -n "."
  sleep 1
done
echo ""

echo "Checking log for signal timer activity..."
if grep -q "signal_timer" /tmp/butt_headless.log; then
  echo "✅ stream_signal_timer is running"
else
  echo "❌ stream_signal_timer NOT FOUND in logs"
fi

echo "Stopping..."
curl -s -H "Authorization: Bearer $TOKEN" \
     -d "command=stop_streaming" \
     http://localhost:8080/api/control

kill $PID
wait $PID 2>/dev/null || true

echo "Log analysis:"
grep -i "timer\|signal" /tmp/butt_headless.log | tail -20
EOF

chmod +x test_timers_headless.sh
./test_timers_headless.sh "<your_token>"
```

---

## Patch unifié (pour application rapide)

```bash
# Générer le patch
cat > /tmp/fix_timers_migration.patch << 'EOF'
--- a/src/FLTK/fl_timer_funcs.cpp
+++ b/src/FLTK/fl_timer_funcs.cpp
@@ -850,7 +850,7 @@ void stream_signal_timer(void *) {
         print_info(info_buf, 1);
       }
-      Fl::repeat_timeout(cfg.main.signal_threshold, &stream_signal_timer);
+      butt_repeat_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);
       reset = 1;
     }
   }
@@ -873,7 +873,7 @@ void stream_signal_timer(void *) {
       print_info(info_buf, 0);
     }
-    Fl::add_timeout(cfg.main.signal_threshold, &stream_signal_timer);
+    butt_add_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);
     return;
   }
 
@@ -879,7 +879,7 @@ void stream_signal_timer(void *) {
   }
 
   if (reset == 0) {
-    Fl::add_timeout(cfg.main.signal_threshold, &stream_signal_timer);
+    butt_add_timeout(cfg.main.signal_threshold, stream_signal_timer, NULL);
   }
 }
 
@@ -903,7 +903,7 @@ void record_signal_timer(void *) {
         print_info(info_buf, 1);
       }
-      Fl::repeat_timeout(cfg.main.signal_threshold, &record_signal_timer);
+      butt_repeat_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);
       reset = 1;
     }
   }
@@ -909,7 +909,7 @@ void record_signal_timer(void *) {
   }
 
   if (reset == 0) {
-    Fl::add_timeout(cfg.main.signal_threshold, &record_signal_timer);
+    butt_add_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);
     return;
   }
 
@@ -935,7 +935,7 @@ void record_signal_timer(void *) {
       print_info(info_buf, 1);
     }
-    Fl::repeat_timeout(cfg.main.signal_threshold, &record_signal_timer);
+    butt_repeat_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);
     reset = 1;
   }
 
@@ -941,7 +941,7 @@ void record_signal_timer(void *) {
   }
 
   if (reset == 0) {
-    Fl::add_timeout(cfg.main.signal_threshold, &record_signal_timer);
+    butt_add_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);
     return;
   }
 
@@ -965,7 +965,7 @@ void record_signal_timer(void *) {
   }
 
   if (reset == 0) {
-    Fl::add_timeout(cfg.main.signal_threshold, &record_signal_timer);
+    butt_add_timeout(cfg.main.signal_threshold, record_signal_timer, NULL);
   }
 }
 
@@ -1013,7 +1013,7 @@ void wait_for_radioco_timer(void *) {
     return;
   }
 
-  Fl::add_timeout(1.0, &wait_for_radioco_timer);
+  butt_add_timeout(1.0, wait_for_radioco_timer, NULL);
 }
 
 void update_song(void *user_data) {
@@ -1136,7 +1136,7 @@ void update_song(void *user_data) {
   if (cfg.main.song_update == SONG_UPDATE_MANUAL) {
     // ...
   } else {
-    Fl::add_timeout(0.1, &update_song);
+    butt_add_timeout(0.1, update_song, NULL);
   }
 }
 
@@ -1170,7 +1170,7 @@ void update_song(void *user_data) {
     // ...
   } else {
-    Fl::add_timeout(0.1, &update_song);
+    butt_add_timeout(0.1, update_song, NULL);
   }
 }
 
@@ -1176,7 +1176,7 @@ void songfile_timer(void *) {
   // ...
   
-  Fl::repeat_timeout(1.0, &songfile_timer);
+  butt_repeat_timeout(1.0, songfile_timer, NULL);
 }
 
@@ -1211,7 +1211,10 @@ void songfile_timer(void *) {
   }
 
   if (next_id != -1) {
-    Fl::awake(update_song_on_main_thread, (void *)(intptr_t)next_id);
+    if (g_headless_mode)
+      headless_inject_command(update_song_on_main_thread, (void *)(intptr_t)next_id);
+    else
+      Fl::awake(update_song_on_main_thread, (void *)(intptr_t)next_id);
   }
 }
 
@@ -1235,7 +1238,7 @@ void song_url_timer(void *) {
   // ...
   
-  Fl::repeat_timeout(5, &song_url_timer);
+  butt_repeat_timeout(5, song_url_timer, NULL);
 }
 
 void app_timer(void *) {
@@ -1265,7 +1268,7 @@ void app_timer(void *) {
   // ...
   
-  Fl::repeat_timeout(5, &app_timer);
+  butt_repeat_timeout(5, app_timer, NULL);
 }
EOF

# Appliquer le patch
cd /Users/ogrieco/stereoTool_testSDK/butt-enhanced
patch -p1 < /tmp/fix_timers_migration.patch

# Vérifier qu'il ne reste plus de Fl::*_timeout
grep -n "Fl::add_timeout\|Fl::repeat_timeout" src/FLTK/fl_timer_funcs.cpp
# Attendu : aucune ligne (ou uniquement dans les commentaires)
```

---

## Documentation à mettre à jour

### `docs/MIGRATION_FLTK_FREE_HEADLESS.md`

Mettre à jour le statut :

```markdown
## Migration Status

- [x] Step 1: Replace main event loop
- [x] Step 2: Abstract timer registration (butt_add_timeout)
- [x] Step 3: Port display_info_timer
- [x] Step 4: Port VU meter timer
- [x] Step 5: Remove Fl::awake from web_api (use command queue)
- [x] Step 6: Port signal/silence detection timers ✅ **DONE**
- [x] Step 7: Port song metadata timers ✅ **DONE**
```

---

## Résumé des modifications

| Fichier | Lignes modifiées | Type changement |
|---|---|---|
| `src/FLTK/fl_timer_funcs.cpp` | 15 lignes | Remplacement Fl::*_timeout → butt_*_timeout |
| `docs/MIGRATION_FLTK_FREE_HEADLESS.md` | 3 lignes | Mise à jour statut |
| **Total** | **18 lignes** | **Migration complète** |

---

## Estimation

- **Modifications code:** 30 minutes (recherche + remplacement systématique)
- **Tests:** 1 heure (signal, song, stress test)
- **Documentation:** 15 minutes
- **Total:** ~2 heures

---

## Validation finale (checklist)

```bash
# ✅ 1. Aucun Fl::add_timeout restant dans fl_timer_funcs.cpp
grep "Fl::add_timeout\|Fl::repeat_timeout" src/FLTK/fl_timer_funcs.cpp
# Attendu : 0 résultat

# ✅ 2. Compilation OK
make clean && make -j4

# ✅ 3. Mode headless démarre
./butt -H

# ✅ 4. Signal timer fonctionne après 1ère détection
# (test décrit ci-dessus)

# ✅ 5. Song metadata update fonctionne
# (test décrit ci-dessus)

# ✅ 6. Pas de régression mode GUI
./butt
# Tester manuellement les fonctions signal/song

# ✅ 7. Documentation synchronisée
cat docs/MIGRATION_FLTK_FREE_HEADLESS.md | grep "Step 6\|Step 7"
# Attendu : [x] et checkmarks
```

---

## 🎯 Fin URGENT 4/4

Après cette correction, **les 4 actions urgentes sont complètes** :

1. ✅ Web API sécurisée (auth + localhost)
2. ✅ Travail commité (5 commits structurés)
3. ✅ Data races corrigées (toggles via queue + atomics)
4. ✅ Timers migrés (signal/silence/song fonctionnels en headless)

→ **Prêt pour release candidate**
