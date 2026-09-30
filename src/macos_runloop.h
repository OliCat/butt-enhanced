// macOS RunLoop integration for headless mode
//
// Copyright 2026 by Daniel Noethen.
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2, or (at your option)
// any later version.

#ifndef MACOS_RUNLOOP_H
#define MACOS_RUNLOOP_H

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __APPLE__

// Démarre la RunLoop macOS dans un thread séparé
// Nécessaire pour que PortAudio/CoreAudio fonctionne en mode headless
// Retourne 0 en cas de succès, -1 en cas d'erreur
int macos_runloop_start(void);

// Arrête la RunLoop macOS
void macos_runloop_stop(void);

// Vérifie si la RunLoop est active
bool macos_runloop_is_running(void);

#else

// Stubs pour les plateformes non-macOS
static inline int macos_runloop_start(void) { return 0; }
static inline void macos_runloop_stop(void) {}
static inline bool macos_runloop_is_running(void) { return false; }

#endif // __APPLE__

#ifdef __cplusplus
}
#endif

#endif // MACOS_RUNLOOP_H
