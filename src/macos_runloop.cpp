// macOS RunLoop integration for headless mode
// This is necessary for PortAudio/CoreAudio to work correctly without FLTK
//
// Copyright 2026 by Daniel Noethen.
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2, or (at your option)
// any later version.

#ifdef __APPLE__

#import <Foundation/Foundation.h>
#import <CoreFoundation/CoreFoundation.h>
#include <pthread.h>
#include <stdio.h>

static pthread_t runloop_thread;
static bool runloop_running = false;
static CFRunLoopRef main_runloop = NULL;

// Thread qui exécute la RunLoop macOS
static void* runloop_thread_func(void* arg) {
    @autoreleasepool {
        printf("[DEBUG]  MACOS_RUNLOOP: Démarrage de la RunLoop\n");
        fflush(stdout);
        
        // Obtenir la RunLoop du thread courant
        main_runloop = CFRunLoopGetCurrent();
        
        // Ajouter une source dummy pour que la RunLoop ne se termine pas immédiatement
        CFRunLoopSourceContext context = {0};
        CFRunLoopSourceRef source = CFRunLoopSourceCreate(NULL, 0, &context);
        CFRunLoopAddSource(main_runloop, source, kCFRunLoopDefaultMode);
        
        runloop_running = true;
        
        // Exécuter la RunLoop
        // Elle tournera jusqu'à ce qu'on appelle CFRunLoopStop()
        CFRunLoopRun();
        
        printf("[DEBUG]  MACOS_RUNLOOP: RunLoop arrêtée\n");
        fflush(stdout);
        
        CFRelease(source);
        runloop_running = false;
        main_runloop = NULL;
    }
    return NULL;
}

extern "C" {

int macos_runloop_start(void) {
    if (runloop_running) {
        printf("[WARN]   MACOS_RUNLOOP: RunLoop déjà démarrée\n");
        return -1;
    }
    
    printf("[DEBUG]  MACOS_RUNLOOP: Création du thread RunLoop\n");
    fflush(stdout);
    
    if (pthread_create(&runloop_thread, NULL, runloop_thread_func, NULL) != 0) {
        printf("[ERROR]  MACOS_RUNLOOP: Échec création thread\n");
        return -1;
    }
    
    // Attendre que la RunLoop soit démarrée
    int timeout = 100; // 1 seconde
    while (!runloop_running && timeout > 0) {
        usleep(10000); // 10ms
        timeout--;
    }
    
    if (!runloop_running) {
        printf("[ERROR]  MACOS_RUNLOOP: Timeout démarrage RunLoop\n");
        return -1;
    }
    
    printf("[OK]  MACOS_RUNLOOP: RunLoop démarrée avec succès\n");
    fflush(stdout);
    return 0;
}

void macos_runloop_stop(void) {
    if (!runloop_running || main_runloop == NULL) {
        return;
    }
    
    printf("[DEBUG]  MACOS_RUNLOOP: Arrêt de la RunLoop\n");
    fflush(stdout);
    
    CFRunLoopStop(main_runloop);
    pthread_join(runloop_thread, NULL);
    
    printf("[OK]  MACOS_RUNLOOP: RunLoop arrêtée\n");
    fflush(stdout);
}

bool macos_runloop_is_running(void) {
    return runloop_running;
}

} // extern "C"

#endif // __APPLE__
