#include "timer_abstraction.h"
#include "butt.h"
#include "headless_event_loop.h"
#include "fl_timer_funcs.h"
#include <FL/Fl.H>
#include <map>
#include <mutex>

// We need to map callbacks to headless timer IDs for removal
static std::map<void (*)(void *), int> g_headless_timer_map;
static std::mutex g_timer_map_mutex;

void butt_add_timeout(double seconds, void (*callback)(void *),
                      void *userdata) {
  if (g_headless_mode) {
    int id =
        headless_add_timeout(seconds, (timer_callback_t)callback, userdata);
    
    extern void vu_meter_timer(void *);
    if (callback == vu_meter_timer) {
      printf("[DEBUG]  TIMER_ADD: vu_meter_timer ajouté avec ID=%d, delay=%.3fs\n", id, seconds);
      fflush(stdout);
    }

    std::lock_guard<std::mutex> lock(g_timer_map_mutex);
    g_headless_timer_map[callback] = id;
  } else {
    Fl::add_timeout(seconds, callback, userdata);
  }
}

void butt_repeat_timeout(double seconds, void (*callback)(void *),
                         void *userdata) {
  if (g_headless_mode) {
    extern void vu_meter_timer(void *);
    if (callback == vu_meter_timer) {
      printf("[DEBUG]  TIMER_REPEAT: vu_meter_timer, suppression ancien timer\n");
      fflush(stdout);
    }
    
    int old_timer_id = -1;
    // Remove existing timer for this callback if it exists
    // (to avoid multiple timers for the same callback)
    {
      std::lock_guard<std::mutex> lock(g_timer_map_mutex);
      auto it = g_headless_timer_map.find(callback);
      if (it != g_headless_timer_map.end()) {
        old_timer_id = it->second;
        if (callback == vu_meter_timer) {
          printf("[DEBUG]  TIMER_REPEAT: Ancien timer ID=%d trouvé\n", old_timer_id);
          fflush(stdout);
        }
        g_headless_timer_map.erase(it);
      } else {
        if (callback == vu_meter_timer) {
          printf("[DEBUG]  TIMER_REPEAT: Aucun ancien timer trouvé pour vu_meter_timer\n");
          fflush(stdout);
        }
      }
    }
    
    // Remove the old timer from the headless event loop (outside the map mutex)
    if (old_timer_id != -1) {
      if (callback == vu_meter_timer) {
        printf("[DEBUG]  TIMER_REPEAT: Suppression de l'ancien timer ID=%d\n", old_timer_id);
        fflush(stdout);
      }
      headless_remove_timeout(old_timer_id);
    }
    
    // Add a repeating timeout (more efficient than one-shot that re-registers)
    printf("[DEBUG]  TIMER_REPEAT: Avant headless_add_repeating_timeout()\n");
    fflush(stdout);
    int id = headless_add_repeating_timeout(seconds, (timer_callback_t)callback, userdata);
    if (callback == vu_meter_timer) {
      printf("[DEBUG]  TIMER_REPEAT: Nouveau timer répétitif créé avec ID=%d\n", id);
      fflush(stdout);
    } else {
      printf("[DEBUG]  TIMER_REPEAT: Nouveau timer créé avec ID=%d (callback différent)\n", id);
      fflush(stdout);
    }
    
    {
      std::lock_guard<std::mutex> lock(g_timer_map_mutex);
      g_headless_timer_map[callback] = id;
    }
    printf("[DEBUG]  TIMER_REPEAT: Timer ajouté à la map\n");
    fflush(stdout);
  } else {
    Fl::repeat_timeout(seconds, callback, userdata);
  }
}

void butt_remove_timeout(void (*callback)(void *)) {
  if (g_headless_mode) {
    std::lock_guard<std::mutex> lock(g_timer_map_mutex);
    auto it = g_headless_timer_map.find(callback);
    if (it != g_headless_timer_map.end()) {
      headless_remove_timeout(it->second);
      g_headless_timer_map.erase(it);
    }
  } else {
    Fl::remove_timeout(callback);
  }
}
