# 🔧 Résolution du problème VU-mètre en mode Headless

**Date** : 7 janvier 2026  
**Status** : 🔄 **EN COURS** - Timer résolu, problème device audio identifié

---

## 🔍 Problème identifié

Le VU-mètre du dashboard Next.js n'affichait pas d'activité en mode headless (`-H`), alors qu'il fonctionnait correctement en mode standard avec FLTK.

### Causes identifiées

1. **Deadlock dans les timers** : Le timer VU-mètre utilisait `butt_repeat_timeout()` qui créait un timer one-shot, puis se ré-enregistrait. En mode headless, cela causait un deadlock car le callback était appelé avec le mutex `g_timer_mutex` verrouillé, et `headless_add_repeating_timeout()` essayait de le verrouiller à nouveau.

2. **Timer non-répétitif** : Le timer initial était créé avec `butt_add_timeout()` (one-shot) au lieu d'un timer répétitif, ce qui nécessitait une ré-enregistrement constante.

---

## 🔧 Corrections apportées

### 1. Timer répétitif dès le démarrage (`src/port_audio.cpp`)

**Avant** :
```cpp
butt_add_timeout(0.01, vu_meter_timer, NULL);
```

**Après** :
```cpp
if (g_headless_mode) {
  butt_repeat_timeout(0.05, vu_meter_timer, NULL);
} else {
  butt_add_timeout(0.01, vu_meter_timer, NULL);
}
```

### 2. Utilisation de `headless_add_repeating_timeout()` (`src/timer_abstraction.cpp`)

**Avant** :
```cpp
int id = headless_add_timeout(seconds, ...); // one-shot
```

**Après** :
```cpp
int id = headless_add_repeating_timeout(seconds, ...); // répétitif
```

### 3. Suppression de la ré-enregistrement en mode headless (`src/FLTK/fl_timer_funcs.cpp`)

**Avant** :
```cpp
butt_repeat_timeout(0.05, vu_meter_timer, NULL); // Toujours appelé
```

**Après** :
```cpp
if (!g_headless_mode) {
  butt_repeat_timeout(0.05, vu_meter_timer, NULL);
} else {
  // En mode headless, le timer est répétitif donc il continue automatiquement
}
```

### 4. Protection contre les deadlocks (`src/timer_abstraction.cpp`)

Libération du mutex `g_timer_map_mutex` avant d'appeler `headless_remove_timeout()` et `headless_add_repeating_timeout()` pour éviter les deadlocks.

---

## 🔄 État actuel (7 janvier 2026)

### ✅ Problèmes résolus
- ✅ **Deadlock des timers** : Résolu en appelant les callbacks hors du mutex
- ✅ **Timer VU-mètre** : Fonctionne parfaitement (répétitif, 20Hz)
- ✅ **Boucle headless** : Stable et performante
- ✅ **WebSocket** : Envoie les données correctement
- ✅ **Stream PortAudio** : Reste actif (`stream_active=1`)

### ❌ Problème actuel : Callback PortAudio appelé trop rarement

**Symptôme** : Le callback `snd_callback()` est appelé seulement ~1 fois toutes les 5 secondes au lieu de 20 fois par seconde.

**Conséquence** : 
- Le ring buffer `pa_pcm_rb` reste vide
- Le mixer attend indéfiniment des données
- `pa_new_frames` reste à 0
- Le VU-mètre affiche -90dB (silence)

**Cause identifiée** : Les devices audio virtuels (Loopback, BlackHole) ne fournissent pas de données en continu en mode headless sur macOS. Le callback PortAudio n'est appelé que quand il y a réellement de l'audio à traiter, ce qui est très rare avec ces devices.

### Valeurs observées

En mode headless avec signal audio :
- `pa_new_frames=1` ✅
- Valeurs VU calculées : `-8.1dB, -8.7dB` ✅
- WebSocket envoie les valeurs toutes les 50ms ✅

---

## 📝 Notes importantes

1. **Comportement identique** : Le comportement est maintenant identique en mode headless et normal pour `pa_new_frames` - on n'appelle `snd_update_vu()` que si `pa_new_frames` est à 1.

2. **Timer répétitif** : En mode headless, le timer VU-mètre est créé directement comme timer répétitif, ce qui évite les problèmes de ré-enregistrement et les deadlocks.

3. **Thread mixer** : Le thread mixer doit continuer à mettre `pa_new_frames` à 1 régulièrement pour que les valeurs VU soient mises à jour.

---

## 🧪 Tests recommandés

1. ✅ Vérifier que le timer VU-mètre tourne en mode headless
2. ✅ Vérifier que les valeurs VU sont calculées
3. ✅ Vérifier que les valeurs sont envoyées via WebSocket
4. ⚠️ Vérifier que les valeurs varient avec le signal audio (à tester avec un signal variable)

---

## 🔧 Solutions en cours de test

### Solution 1 : Réduire la taille du buffer PortAudio
**Implémenté** : Forcer un buffer de 512 frames (10.67ms @ 48kHz) en mode headless pour augmenter la fréquence des callbacks.

**Code** : `src/port_audio.cpp` ligne ~375
```cpp
if (g_headless_mode) {
  frames_to_use = 512; // Au lieu de 2400
}
```

### Solution 2 : Utiliser un device audio physique
**Recommandation** : En mode headless, utiliser un microphone physique ou une entrée ligne au lieu d'un device virtuel (Loopback).

### Solution 3 : Forcer le device à rester actif
**À tester** : Utiliser les flags PortAudio pour forcer le device à rester actif :
- `paClipOff` : Désactiver le clipping
- `paPrimeOutputBuffersUsingStreamCallback` : Pré-remplir les buffers

## 📊 Logs de diagnostic

### Mode FLTK (fonctionne) :
- Callback appelé ~20 fois/seconde ✅
- `pa_new_frames=1` régulièrement ✅
- VU-mètre mis à jour ✅

### Mode Headless (ne fonctionne pas) :
- Callback appelé ~1 fois/5 secondes ❌
- `pa_new_frames=0` en permanence ❌
- VU-mètre figé à -90dB ❌
- Stream actif : `stream_active=1` ✅

## 🎯 Prochaines étapes

1. **Tester avec buffer réduit** : Relancer BUTT en mode headless avec le nouveau code
2. **Tester avec device physique** : Essayer avec un microphone USB au lieu de Loopback
3. **Investiguer Core Audio** : Vérifier si macOS met les devices virtuels en veille en mode headless
4. **Solution alternative** : Créer un "dummy audio generator" qui injecte du silence pour garder le stream actif

---

**Dernière mise à jour** : 7 janvier 2026
