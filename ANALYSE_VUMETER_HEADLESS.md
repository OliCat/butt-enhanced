# 🔍 Analyse du problème VU-mètre en mode Headless

**Date** : 6 janvier 2026  
**Problème** : Le VU-mètre du dashboard Next.js n'affiche pas d'activité en mode headless (`-H`), alors qu'il fonctionne correctement en mode standard.

---

## 📋 Observations du code

### 1. Architecture du VU-mètre

Le système de VU-mètre fonctionne en plusieurs étapes :

1. **Collecte des données audio** : Le thread mixer (`snd_mixer_thread`) traite les échantillons audio et met à jour `pa_new_frames = 1` (ligne 1080 de `port_audio.cpp`)

2. **Timer périodique** : `vu_meter_timer()` est appelé toutes les 50ms (20Hz) via `butt_repeat_timeout(0.05, vu_meter_timer, NULL)`

3. **Mise à jour VU** : Si `pa_new_frames` est vrai, `vu_meter_timer()` appelle `snd_update_vu(0)` qui :
   - Calcule les niveaux RMS et peak depuis les buffers audio
   - Appelle `vu_meter()` avec ces valeurs
   - Remet `pa_new_frames` à 0

4. **Stockage des valeurs** : `vu_meter()` met à jour les variables globales :
   - `left_instant_dB`
   - `right_instant_dB`
   - `left_peak_dB`
   - `right_peak_dB`

5. **Envoi WebSocket** : `web_api.cpp` lit ces variables dans `get_status_json()` et les envoie via WebSocket toutes les 50ms (20Hz)

### 2. Problème identifié

#### ⚠️ Problème principal : Timer non-répétitif en mode headless

Dans `timer_abstraction.cpp`, la fonction `butt_repeat_timeout()` utilise `headless_add_timeout()` qui crée un timer **one-shot** (non-répétitif) :

```cpp
void butt_repeat_timeout(double seconds, void (*callback)(void *), void *userdata) {
  if (g_headless_mode) {
    // In headless mode, we just add another one-shot timeout
    int id = headless_add_timeout(seconds, (timer_callback_t)callback, userdata);
    // ...
  }
}
```

Le timer se ré-enregistre lui-même dans `vu_meter_timer()`, donc cela **devrait fonctionner**. Cependant, il y a un problème potentiel :

#### 🔴 Problème secondaire : Utilisation de `headless_add_timeout` au lieu de `headless_add_repeating_timeout`

Le code utilise `headless_add_timeout()` (one-shot) alors qu'il existe `headless_add_repeating_timeout()` dans `headless_event_loop.cpp` qui est conçue pour les timers répétitifs. Bien que le timer se ré-enregistre, utiliser un timer répétitif serait plus efficace et plus fiable.

#### 🟡 Problème potentiel : Synchronisation `pa_new_frames`

La variable `pa_new_frames` est mise à jour dans le thread mixer (`snd_mixer_thread`) ligne 1080 de `port_audio.cpp`. Si ce thread ne tourne pas ou ne met pas à jour cette variable, le VU-mètre ne sera jamais mis à jour.

#### 🟡 Problème potentiel : Initialisation du timer

Le timer VU-mètre est initialisé dans `snd_open_streams()` ligne 522 :
```cpp
g_vu_meter_timer_is_active = 1;
butt_add_timeout(0.01, vu_meter_timer, NULL);
```

Cette initialisation se fait **avant** que `headless_event_loop_run()` ne soit appelé. Si la boucle d'événements headless n'est pas encore démarrée, le timer pourrait ne pas être enregistré correctement.

---

## 🔧 Solutions proposées

### Solution 1 : Utiliser `headless_add_repeating_timeout` pour les timers répétitifs

**Fichier** : `src/timer_abstraction.cpp`

Modifier `butt_repeat_timeout()` pour utiliser `headless_add_repeating_timeout()` au lieu de `headless_add_timeout()` :

```cpp
void butt_repeat_timeout(double seconds, void (*callback)(void *), void *userdata) {
  if (g_headless_mode) {
    int id = headless_add_repeating_timeout(seconds, (timer_callback_t)callback, userdata);
    std::lock_guard<std::mutex> lock(g_timer_map_mutex);
    g_headless_timer_map[callback] = id;
  } else {
    Fl::repeat_timeout(seconds, callback, userdata);
  }
}
```

**Avantages** :
- Plus efficace (pas besoin de se ré-enregistrer)
- Plus fiable (pas de risque de rater une exécution)
- Comportement cohérent avec FLTK

### Solution 2 : Vérifier que le timer est bien démarré après l'initialisation de la boucle headless

**Fichier** : `src/butt.cpp`

S'assurer que `snd_open_streams()` est appelé **après** `headless_event_loop_init()` et que le timer est démarré après que la boucle soit prête.

### Solution 3 : Ajouter des logs de débogage

Ajouter des logs pour vérifier :
1. Que `vu_meter_timer()` est bien appelé en mode headless
2. Que `pa_new_frames` est bien mis à jour
3. Que `snd_update_vu()` est bien appelé
4. Que les valeurs VU sont bien calculées

---

## 🧪 Tests à effectuer

1. **Vérifier que le timer tourne** :
   - Ajouter un log dans `vu_meter_timer()` pour confirmer qu'il est appelé
   - Vérifier la fréquence d'appel (devrait être ~20Hz)

2. **Vérifier `pa_new_frames`** :
   - Ajouter un log dans `snd_mixer_thread()` pour confirmer que `pa_new_frames = 1` est bien exécuté
   - Vérifier que `pa_new_frames` est bien remis à 0 dans `snd_update_vu()`

3. **Vérifier les valeurs VU** :
   - Ajouter un log dans `vu_meter()` pour voir les valeurs calculées
   - Vérifier que les variables globales sont bien mises à jour

4. **Vérifier l'envoi WebSocket** :
   - Vérifier que `get_status_json()` lit bien les bonnes valeurs
   - Vérifier que les WebSockets sont bien envoyés (logs dans `web_api.cpp`)

---

## 📝 Recommandations

1. **Priorité haute** : Implémenter la Solution 1 (utiliser `headless_add_repeating_timeout`)
2. **Priorité moyenne** : Ajouter des logs de débogage pour diagnostiquer le problème exact
3. **Priorité basse** : Vérifier l'ordre d'initialisation des composants

---

## 🔍 Points à investiguer

1. Le thread mixer (`snd_mixer_thread`) tourne-t-il en mode headless ?
2. Les buffers audio (`stream_buf`, `record_buf`) sont-ils bien remplis ?
3. La fonction `snd_update_vu()` lit-elle les bons buffers ?
4. Y a-t-il une différence dans le traitement audio entre mode standard et headless ?

---

## 📚 Fichiers concernés

- `src/vu_meter.cpp` : Calcul et stockage des valeurs VU
- `src/FLTK/fl_timer_funcs.cpp` : Timer VU-mètre
- `src/port_audio.cpp` : Traitement audio et mise à jour `pa_new_frames`
- `src/timer_abstraction.cpp` : Abstraction des timers FLTK/Headless
- `src/headless_event_loop.cpp` : Boucle d'événements headless
- `src/web_api.cpp` : API Web et WebSocket pour le dashboard
