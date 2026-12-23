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
    std::lock_guard<std::mutex> lock(g_timer_map_mutex);
    g_headless_timer_map[callback] = id;
  } else {
    Fl::add_timeout(seconds, callback, userdata);
  }
}

void butt_repeat_timeout(double seconds, void (*callback)(void *),
                         void *userdata) {
  if (g_headless_mode) {
    int old_timer_id = -1;
    // Remove existing timer for this callback if it exists
    {
      std::lock_guard<std::mutex> lock(g_timer_map_mutex);
      auto it = g_headless_timer_map.find(callback);
      if (it != g_headless_timer_map.end()) {
        old_timer_id = it->second;
        g_headless_timer_map.erase(it);
      }
    }
    
    // Remove the old timer from the headless event loop
    if (old_timer_id != -1) {
      headless_remove_timeout(old_timer_id);
    }
    
    // Like Fl::repeat_timeout(): fires once, the callback re-arms itself
    int id = headless_add_timeout(seconds, (timer_callback_t)callback, userdata);
    
    {
      std::lock_guard<std::mutex> lock(g_timer_map_mutex);
      g_headless_timer_map[callback] = id;
    }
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
