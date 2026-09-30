# 📋 BACKLOG - Améliorations à implémenter

**Date** : 30 septembre 2026  
**Contexte** : Suite à la revue de code et aux corrections urgentes (URGENT 1-4)  
**Statut** : 🎯 En attente de priorisation

---

## 📊 Résumé des actions réalisées

### ✅ Terminé et validé
1. **URGENT 1/4** : Web API sécurisée (Bearer token + localhost)
2. **URGENT 2/4** : 9 commits structurés, 0 fichier untracked
3. **URGENT 3/4** : 3 data races corrigées (toggles via command queue)
4. **URGENT 4/4** : 10 timers migrés vers abstraction headless
5. **Nettoyage** : 6 fichiers backup supprimés (~200K)
6. **Logs** : 55 emojis remplacés par préfixes texte
7. **Tests manuels** : Pipeline audio validé (Qobuz → StereoTool → Audition)

### ⏳ En attente

---

## 🎯 BACKLOG PAR PRIORITÉ

### 🔶 Priorité MOYENNE (à faire prochainement)

#### 1. Packaging Web UI
**Problème** : La Web UI React n'est pas intégrée dans les paquets de distribution

**À faire :**
- [ ] `debian/install` : ajouter règle pour copier `web-ui/dist/` vers `/usr/share/butt/web-ui`
- [ ] `debian/rules` : vérifier que le build inclut `npm run build` pour React
- [ ] `build_macos_bundle.sh` : copier `web-ui/dist/` dans `Butt.app/Contents/Resources/web-ui/`
- [ ] `Makefile.am` : ajouter `EXTRA_DIST += web-ui/` pour `make dist`
- [ ] Tester installation Debian avec Web UI fonctionnelle

**Effort estimé** : 2-3 heures  
**Impact** : Web UI accessible après installation standard

---

#### 2. Cycle de vie headless (shutdown atomique)
**Problème** : `headless_event_loop_shutdown()` n'est jamais appelé, `_exit(0)` brutal

**À faire :**
- [ ] Ajouter flag global `g_shutdown_requested` (atomique)
- [ ] Modifier signaux (SIGINT/SIGTERM) pour setter le flag au lieu de `_exit()`
- [ ] Boucle headless vérifie le flag et sort proprement
- [ ] Appeler `headless_event_loop_shutdown()` au exit
- [ ] Tester Ctrl+C en mode headless (cleanup propre, pas de corruption)

**Effort estimé** : 1-2 heures  
**Impact** : Évite corruption fichiers config, logs propres à l'arrêt

---

#### 3. Tests streaming Icecast
**Problème** : Streaming non testé avec le pipeline traité (StereoTool + AES67)

**À faire :**
- [ ] Configurer serveur Icecast de test (local ou Radio Cause Commune)
- [ ] Lancer BUTT avec streaming + StereoTool actif
- [ ] Vérifier qualité audio côté récepteur (OBS, VLC)
- [ ] Tester détection signal/silence pendant streaming
- [ ] Tester reconnexion automatique (couper réseau 10 secondes)
- [ ] Valider métadonnées (titre/chanson) mises à jour en temps réel

**Effort estimé** : 1 heure (test manuel)  
**Impact** : Validation complète du système en production

---

#### 4. Documentation README mise à jour
**Problème** : README ne mentionne pas les nouvelles fonctionnalités

**À faire :**
- [ ] Ajouter section "Web API & Authentication"
- [ ] Documenter flags CLI (`-H` pour headless, `BUTT_WEB_PORT`, `BUTT_WEB_BIND`)
- [ ] Ajouter exemples curl avec token
- [ ] Screenshots du dashboard React
- [ ] Mentionner StereoTool/AES67/BlackHole integrations

**Effort estimé** : 1-2 heures  
**Impact** : Onboarding plus facile pour nouveaux membres

---

#### 5. Configuration signal/silence defaults
**Problème** : `signal_threshold` et `silence_threshold` à 0 par défaut (désactivé)

**À faire :**
- [ ] Définir valeurs par défaut réalistes (ex: 5 secondes)
- [ ] Documenter recommandations dans UI
- [ ] Vérifier comportement avec configs existantes (backward compat)

**Effort estimé** : 30 minutes  
**Impact** : Fonctionnalité utile activée par défaut

---

### 🟡 Priorité BASSE (quand temps disponible)

#### 6. Nettoyage code mort supplémentaire
**Identifié dans la revue mais non fait :**
- [ ] `update_vu_buffers_post_stereotool()` : fonction vide, supprimer les appels
- [ ] `fl_timer_funcs_intel_patch.cpp` : fichier expérimental, jamais compilé, supprimer
- [ ] Variables inutilisées : `lib_ext`, `lib_name_alt` (stereo_tool.cpp), `call_count` (vu_meter.cpp)
- [ ] Double `#include "timer_abstraction.h"` dans port_audio.cpp

**Effort estimé** : 1 heure  
**Impact** : Maintenabilité, lisibilité

---

#### 7. Optimisations audio temps-réel
**Recommandations de la revue technique :**
- [ ] Pré-allouer buffers dans `snd_stream_thread` et `snd_rec_thread` (éviter malloc)
- [ ] Utiliser `pthread_mutex_trylock()` pour StereoTool dans mixer (éviter xruns)
- [ ] Ring buffer lock-free pour BlackHole (éviter priority inversion)
- [ ] Rendre `pa_new_frames` atomique (`atom_int_t` au lieu de `volatile bool`)

**Effort estimé** : 4-6 heures (nécessite tests poussés)  
**Impact** : Réduction xruns, stabilité audio critique

---

#### 8. Tests automatisés CI/CD
**Objectif** : Détection automatique des régressions

**À faire :**
- [ ] GitHub Actions pour build multi-platform (macOS/Linux)
- [ ] Tests unitaires avec Google Test (focus Web API, timers)
- [ ] Tests d'intégration audio (pipeline minimal)
- [ ] Tests de charge AES67 (paquets/secondes)
- [ ] Linter C++ (clang-tidy, cppcheck)

**Effort estimé** : 1-2 jours  
**Impact** : Qualité code, confiance dans les refactors

---

#### 9. Gestion erreurs Web API avancée
**Améliorations sécurité/robustesse :**
- [ ] Rate limiting (max 100 req/min par IP)
- [ ] Logging des tentatives d'auth échouées
- [ ] HTTPS/TLS via reverse-proxy (documentation Caddy/Nginx)
- [ ] CORS configurable (liste origins au lieu de localhost:5173 fixe)
- [ ] Refresh token (expiration automatique, ex: 24h)

**Effort estimé** : 3-4 heures  
**Impact** : Sécurité renforcée pour déploiements production

---

#### 10. Web UI améliorations
**Fonctionnalités manquantes dans le dashboard React :**
- [ ] Form login avec saisie token (stockage localStorage)
- [ ] Indicateur connexion WebSocket (✅/❌)
- [ ] Graphiques historiques (CPU, mémoire, listeners)
- [ ] Export config JSON depuis UI
- [ ] Mobile responsive (CSS media queries)

**Effort estimé** : 6-8 heures  
**Impact** : UX meilleure pour monitoring à distance

---

### 🟢 Priorité OPTIONNELLE (futur lointain)

Voir `ROADMAP-v2.md` pour les phases 2-5 :
- AES67 étendu (multi-stream, ST 2110)
- Whisper integration (auto-transcription)
- OSC (Open Sound Control)
- WASAPI/PipeWire support
- Docker container
- IA/suggestions automatiques

---

## 📅 SUGGESTION DE PLANIFICATION

### Semaine prochaine (octobre 2026)
1. ✅ Tests streaming Icecast (1h)
2. ✅ Packaging Web UI Debian (3h)
3. ✅ Cycle de vie headless shutdown (2h)

### Deuxième semaine
1. Documentation README (2h)
2. Nettoyage code mort (1h)
3. Configuration defaults signal/silence (30min)

### Quand nécessaire
- Optimisations audio (si xruns détectés en production)
- Tests CI/CD (quand l'équipe grandit)
- Web UI améliorations (feedback utilisateurs)

---

## 📝 NOTES

### Feedback de test manuel (30 sept. 2026)
> "je viens de ./src/butt ---> tester enregistrement d'un wav d'une musique depuis Qobuz ---> ouverture Adobe Audition ---> rec nickel, traité par StereoTool. l'UI ne m'indique aucun problème. les logs terminal sont propres (initialisation stereotool / aes / blackhole). Pas testé le stream. Mais globalement, ça semble ok."

**Conclusion** : Pipeline audio ✅ validé, reste à tester le streaming

### Liens utiles
- `ROADMAP-v2.md` : Vision produit long terme (18 mois)
- `docs/WEB_API_SECURITY.md` : Documentation sécurité API
- `docs/MIGRATION_FLTK_FREE_HEADLESS.md` : Stratégie migration FLTK
- `PLAN_CORRECTIONS_URGENT.md` : Détails des 4 corrections critiques
- `PLAN_DATA_RACES.md` : Analyse et fix des data races
- `PLAN_MIGRATION_TIMERS.md` : Migration des timers

---

## 🎯 PROCHAINE ÉTAPE

**Recommandation** : Tester le streaming Icecast en conditions réelles (priorité haute, effort faible) pour valider complètement le système avant d'entamer d'autres améliorations.

Ensuite, prioriser le backlog ci-dessus selon les besoins de Radio Cause Commune.

---

**Dernière mise à jour** : 30 septembre 2026  
**Prochaine revue** : Après tests streaming
