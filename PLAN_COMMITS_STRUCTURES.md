# Plan de corrections URGENT — Commits structurés

**Dépend de:** URGENT 1/4 (Web API security)  
**Date:** 30 septembre 2026

---

## 🔴 URGENT 2/4 : Structurer les commits

### Contexte

Le dépôt contient actuellement :
- **13 fichiers modifiés** (non commités) avec ~5800 lignes de diff
- **36 fichiers untracked** contenant toutes les fonctionnalités headless/web

Problèmes :
1. Les 36 fichiers untracked = risque de perte totale
2. Le diff de 13 fichiers mélange 70% reformatage + 30% changements réels
3. Impossible de revert sélectivement

### Stratégie : 5 commits séquentiels

---

## Commit 1/5 : Nouveaux modules (untracked)

**Objectif:** Versionner toute la base headless/web

```bash
# Stage des nouveaux modules C/C++
git add src/mongoose.c
git add src/mongoose.h
git add src/web_api.cpp
git add src/web_api.h
git add src/headless_event_loop.cpp
git add src/headless_event_loop.h
git add src/timer_abstraction.cpp
git add src/timer_abstraction.h
git add src/macos_runloop.cpp
git add src/macos_runloop.h

# Makefile.am (modification nécessaire pour compiler ces modules)
git add src/Makefile.am

git commit -m "feat: add headless event loop and Web API modules

- mongoose.c/h: embedded HTTP/WebSocket server (v7.20)
- web_api.cpp/h: REST API for status and control
- headless_event_loop.cpp/h: alternative to FLTK GUI loop
- timer_abstraction.cpp/h: abstraction for Fl::* vs headless timers
- macos_runloop.cpp/h: CFRunLoop for CoreAudio without FLTK

These modules enable running BUTT without GUI (-H flag) and expose
a web interface for remote control and monitoring."
```

**Validation:** `git status` doit montrer ces fichiers comme staged, plus untracked restants (web-ui, debian, docs).

---

## Commit 2/5 : Pipeline audio modifications

**Objectif:** Commiter les changements de port_audio/stereo_tool/aes67 SANS le reformatage

**Pré-requis:** Séparer le reformatage des vrais changements

```bash
# 1. Voir la différence réelle (ignorer whitespace)
git diff -w src/port_audio.cpp > /tmp/port_audio_real_changes.patch

# 2. Extraire le diff complet (avec whitespace)
git diff src/port_audio.cpp > /tmp/port_audio_full.patch

# 3. Sauvegarder l'état actuel
cp src/port_audio.cpp /tmp/port_audio_current.cpp

# 4. Restaurer HEAD pour ces fichiers
git checkout HEAD -- src/port_audio.cpp
git checkout HEAD -- src/stereo_tool.cpp
git checkout HEAD -- src/aes67_output.cpp
git checkout HEAD -- src/vu_meter.cpp
git checkout HEAD -- src/currentTrackLinux.cpp

# 5. Appliquer UNIQUEMENT les changements réels (sans whitespace)
# ⚠️ Nécessite une édition manuelle ou git apply avec --ignore-whitespace
git apply --ignore-whitespace /tmp/port_audio_real_changes.patch

# 6. Si ça échoue, éditer manuellement :
#    - Ouvrir /tmp/port_audio_full.patch
#    - Ignorer les blocs marqués "reformat" (indentation seule)
#    - Garder les blocs avec vraies modifications logiques

# 7. Commiter
git add src/port_audio.cpp
git add src/stereo_tool.cpp
git add src/aes67_output.cpp
git add src/vu_meter.cpp
git add src/currentTrackLinux.cpp

git commit -m "feat(audio): integrate StereoTool, AES67, BlackHole in pipeline

- port_audio.cpp:
  * Apply StereoTool processing to stream and record buffers
  * Send processed audio to AES67 output and BlackHole
  * Add headless mode support for VU meter timer
  * Remove old USB jitter buffer hacks

- stereo_tool.cpp:
  * Add Linux library paths for .so loading
  * Wrap bundle path helper with __APPLE__ ifdef
  * Remove debug logging in process_samples hot path

- aes67_output.cpp:
  * Add high-precision RTP pacing with nanosleep
  * Remove diagnostic hex dumps
  * Emit silence continuously even without input data

- vu_meter.cpp:
  * Expose instant/peak dB to Web API
  * Use timer abstraction for peak reset

- currentTrackLinux.cpp: add extern C wrapper for C++ linkage"
```

**Alternative simplifiée:** Si la séparation reformatage/logique est trop complexe, commit tels quels avec un message clair :

```bash
git add src/port_audio.cpp src/stereo_tool.cpp src/aes67_output.cpp \
        src/vu_meter.cpp src/currentTrackLinux.cpp

git commit -m "feat(audio): integrate StereoTool, AES67, BlackHole in pipeline

NOTE: This commit includes clang-format reformatting (~70% of changes)
mixed with actual logic changes (~30%). Recommended to review with:
  git diff -w HEAD~1 HEAD  # ignore whitespace changes

Changes:
- Apply StereoTool to stream/record buffers
- Output processed audio to AES67 and BlackHole
- Add headless mode support
- High-precision RTP pacing for AES67
- Expose VU meter data to Web API"
```

---

## Commit 3/5 : FLTK/headless integration

**Objectif:** Modifications dans butt.cpp et FLTK pour le mode headless

```bash
git add src/butt.cpp
git add src/butt.h
git add src/port_audio.h
git add src/FLTK/fl_funcs.cpp
git add src/FLTK/fl_timer_funcs.cpp

git commit -m "feat(headless): add -H flag and integrate headless mode

- butt.cpp/h:
  * Parse -H command line flag to enable headless mode
  * Initialize headless event loop or GUI loop based on flag
  * Start Web API server on port 8080
  * Add extern g_headless_mode global

- port_audio.h: make pa_new_frames volatile bool

- fl_funcs.cpp:
  * Redirect print_info to stdout in headless mode
  * Add *_on_main_thread callbacks for Web API commands

- fl_timer_funcs.cpp:
  * Migrate 27 timers from Fl::*_timeout to butt_*_timeout
  * Add headless guards for GUI-only operations (LCD, labels)
  * Use butt_repeat_timeout for VU meter in headless mode"
```

---

## Commit 4/5 : Web UI + packaging

**Objectif:** Ajouter l'interface web et le packaging Debian

```bash
# Web UI
git add web-ui/src/
git add web-ui/public/
git add web-ui/index.html
git add web-ui/package.json
git add web-ui/package-lock.json
git add web-ui/vite.config.js
git add web-ui/tailwind.config.js
git add web-ui/postcss.config.js

# Note: web-ui/dist/ reste ignoré (artefact build)
# Mais il faut l'ajouter à EXTRA_DIST pour make dist

# Debian packaging
git add debian/
git add build_debian_package.sh

# Documentation
git add HEADLESS_MODE.md
git add ROADMAP-v2.md
git add ANALYSE_VUMETER_HEADLESS.md
git add RESOLUTION_VUMETER_HEADLESS.md
git add docs/MIGRATION_FLTK_FREE_HEADLESS.md
git add docs/CONFIGURER_INTERFACE_AES67.md
git add docs/DEBIAN13_NOTES.md
git add docs/FIX_DEBIAN_COMPAT.md
git add docs/GUIDE_CREATION_DEB.md
git add docs/INSTALLATION_DEBIAN.md
git add docs/INSTALL_PORTAUDIO_DEBIAN13.md
git add docs/PLAN_PACKAGING_DEB.md
git add docs/TEST_AES67_MAC_RECEPTEUR.md

# Nouvelle doc sécurité (à créer)
# git add docs/WEB_API_SECURITY.md

git commit -m "feat(web-ui): add React dashboard and Debian packaging

Web UI (React 19 + Vite):
- Dashboard with real-time status via WebSocket (20 Hz)
- Control buttons for stream, record, StereoTool, AES67
- VU meters, server/device selection
- Token-based authentication (see docs/WEB_API_SECURITY.md)

Debian packaging:
- debian/control: build dependencies
- debian/rules: debhelper build rules
- build_debian_package.sh: automated build script

Documentation:
- HEADLESS_MODE.md: architecture and API reference
- ROADMAP-v2.md: product roadmap (18 months)
- Various guides for AES67 and Debian installation"
```

---

## Commit 5/5 : Corrections critiques

**Objectif:** Bugfixes (à faire APRÈS les commits 1-4)

```bash
# Après avoir implémenté URGENT 1/4, 3/4, 4/4
git add src/web_api.cpp
git add src/web_api.h
git add src/FLTK/fl_timer_funcs.cpp
git add src/headless_event_loop.cpp
git add docs/WEB_API_SECURITY.md

git commit -m "fix(security,headless): secure Web API and complete timer migration

Security (URGENT):
- Add Bearer token authentication for /api/status, /api/control, /ws
- Bind to 127.0.0.1 by default (override with BUTT_WEB_BIND)
- Generate random token at startup, display in stdout
- Restrict CORS to localhost dev origin
- Add security headers (CSP, X-Frame-Options)

Headless bugs (URGENT):
- Migrate signal/silence detection timers to butt_*_timeout
  (were dying after first fire in headless mode)
- Migrate update_song, app_timer to abstraction
- Route toggle_stereotool/aes67 via command queue (fix data race)
- Call headless_event_loop_shutdown() on SIGINT/SIGTERM

Closes #12, #15, #18"
```

---

## Workflow complet

```bash
# Phase 0: Préparation
git status  # Voir l'état actuel
git stash -u  # Sauvegarder tout temporairement (backup)

# Phase 1: Commits 1-4 (ordre important)
# ... suivre les instructions ci-dessus pour chaque commit ...

# Phase 2: Implémenter corrections urgentes
# (URGENT 1/4, 3/4, 4/4)

# Phase 3: Commit 5
git add -A
git commit -m "fix(security,headless): ..."

# Phase 4: Validation
git log --oneline -10  # Vérifier structure
make distcheck  # Vérifier compilation
./butt -H  # Tester mode headless
```

---

## Gestion des fichiers problématiques

### À supprimer avant commit (code mort)

```bash
# Makefiles obsolètes trackés
git rm Makefile.backup
git rm Makefile.intel
git rm Makefile.v03
git rm src/Makefile.backup
git rm src/port_audio.cpp.backup_simple
git rm src/port_audio.cpp.backup_usb
git rm src/FLTK/fl_timer_funcs_intel_patch.cpp

# Ajouter au .gitignore
echo "Makefile.backup" >> .gitignore
echo "Makefile.intel" >> .gitignore
echo "Makefile.v03" >> .gitignore
echo "*.backup" >> .gitignore
echo "*_intel_patch.cpp" >> .gitignore
```

### Fichiers à garder untracked (artefacts locaux)

- `butt-enhanced.tar.gz` (63 Mo) - déjà ignoré
- `libStereoTool64.dylib` (119 Mo) - déjà ignoré
- `build/` (194 Mo) - déjà ignoré
- `scripts/*.wav` (21 Mo) - déjà ignoré
- `web-ui/dist/` - à ajouter à .gitignore si pas déjà fait (via `dist/`)
- `web-ui/node_modules/` - déjà ignoré

### À versionner (dans commit 4)

- `web-ui/src/` ✅
- `web-ui/package.json` ✅
- `debian/` ✅
- `build_debian_package.sh` ✅
- Documentation `.md` ✅

---

## Vérifications post-commit

```bash
# 1. Historique propre
git log --oneline --graph -15

# 2. Pas de fichiers untracked importants
git status --porcelain | grep "^??"

# 3. Build fonctionne
./configure && make clean && make -j4

# 4. Mode headless fonctionne
./src/butt -H &
curl http://localhost:8080/api/status  # Doit échouer (401)

# 5. Rollback possible (si besoin)
git revert HEAD  # Annuler dernier commit
git reset --hard HEAD~5  # Retour 5 commits en arrière (DANGER)
```

---

## Estimation

- **Commit 1 (untracked):** 10 min
- **Commit 2 (pipeline audio):** 30-60 min (séparation reformatage)
- **Commit 3 (headless):** 15 min
- **Commit 4 (web-ui + docs):** 15 min
- **Commit 5 (corrections):** Après implémentation URGENT
- **Total commits 1-4:** ~1h30

---

## Risques

⚠️ **Reformatage mélangé:** Le commit 2 contient 70% de reformatage.  
→ Solution: `git diff -w` pour review, ou séparer manuellement.

⚠️ **web-ui/dist non versionné:** Nécessite `npm run build` avant chaque test.  
→ Solution: Ajouter à EXTRA_DIST dans Makefile.am pour `make dist`.

⚠️ **Breaking change auth:** Les intégrations existantes cassées.  
→ Solution: Documenter dans CHANGELOG.md, version bump majeur.

---

## Prochaine étape

Après validation de ces 5 commits → URGENT 3/4 (data races) et URGENT 4/4 (timers).
