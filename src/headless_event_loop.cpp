#include "headless_event_loop.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <queue>
#include <stdio.h>
#include <thread>
#include <vector>

struct Timer {
  int id;
  double interval_seconds;
  std::chrono::steady_clock::time_point next_fire;
  timer_callback_t callback;
  void *userdata;
  bool repeating;
  bool active;
};

struct Command {
  timer_callback_t callback;
  void *userdata;
};

static std::vector<Timer> g_timers;
static std::queue<Command> g_command_queue;
static std::mutex g_timer_mutex;
static std::mutex g_command_mutex;
static std::atomic<bool> g_running{false};
static std::atomic<int> g_next_timer_id{1};

int headless_event_loop_init(void) {
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  g_timers.clear();
  g_next_timer_id = 1;
  return 0;
}

void headless_event_loop_shutdown(void) { g_running = false; }

static int add_timer_internal(double seconds, timer_callback_t callback,
                              void *userdata, bool repeating) {
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  Timer t;
  t.id = g_next_timer_id++;
  t.interval_seconds = seconds;
  t.callback = callback;
  t.userdata = userdata;
  t.repeating = repeating;
  t.active = true;
  t.next_fire = std::chrono::steady_clock::now() +
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(seconds));

  g_timers.push_back(t);
  return t.id;
}

int headless_add_timeout(double seconds, timer_callback_t callback,
                         void *userdata) {
  return add_timer_internal(seconds, callback, userdata, false);
}

int headless_add_repeating_timeout(double seconds, timer_callback_t callback,
                                   void *userdata) {
  int id = add_timer_internal(seconds, callback, userdata, true);
  printf("[DEBUG]  HEADLESS_ADD_REPEATING: Timer créé avec ID=%d, seconds=%.3f, repeating=true\n", id, seconds);
  fflush(stdout);
  return id;
}

void headless_remove_timeout(int timer_id) {
  std::lock_guard<std::mutex> lock(g_timer_mutex);
  for (auto &t : g_timers) {
    if (t.id == timer_id) {
      t.active = false;
      break;
    }
  }
}

int headless_inject_command(timer_callback_t callback, void *userdata) {
  std::lock_guard<std::mutex> lock(g_command_mutex);
  g_command_queue.push({callback, userdata});
  return 0;
}

bool headless_is_running(void) { return g_running; }

int headless_event_loop_run(void) {
  printf("[DEBUG]  HEADLESS_LOOP: Démarrage de la boucle d'événements\n");
  fflush(stdout);
  
  g_running = true;
  
  printf("[DEBUG]  HEADLESS_LOOP: Boucle démarrée, g_running=%d\n", g_running ? 1 : 0);
  fflush(stdout);

  while (g_running) {
    auto now = std::chrono::steady_clock::now();

    // 1. Process Commands (Thread-safe tasks injected from outside)
    {
      std::lock_guard<std::mutex> lock(g_command_mutex);
      while (!g_command_queue.empty()) {
        Command cmd = g_command_queue.front();
        g_command_queue.pop();
        if (cmd.callback) {
          cmd.callback(cmd.userdata);
        }
      }
    }

    // 2. Process Timers
    // Collect callbacks to fire BEFORE calling them (to avoid deadlock)
    std::vector<std::pair<timer_callback_t, void*>> callbacks_to_fire;
    
    {
      std::lock_guard<std::mutex> lock(g_timer_mutex);
      static int timer_loop_count = 0;
      static bool first_log = true;
      timer_loop_count++;
      
      if (first_log || timer_loop_count % 100 == 0) { // Log au début et toutes les secondes
        printf("[DEBUG]  HEADLESS_LOOP: Itération #%d, %d timers actifs\n", timer_loop_count, (int)g_timers.size());
        for (const auto& t : g_timers) {
          auto now = std::chrono::steady_clock::now();
          auto time_until_fire = std::chrono::duration<double>(t.next_fire - now).count();
          printf("[DEBUG]  HEADLESS_LOOP:   Timer ID=%d, repeating=%d, active=%d, time_until_fire=%.3fs\n",
                 t.id, t.repeating ? 1 : 0, t.active ? 1 : 0, time_until_fire);
        }
        fflush(stdout);
        first_log = false;
      }
      
      for (auto it = g_timers.begin(); it != g_timers.end();) {
        if (!it->active) {
          it = g_timers.erase(it);
          continue;
        }

        if (now >= it->next_fire) {
          static int timer_fire_count = 0;
          timer_fire_count++;
          printf("[DEBUG]  HEADLESS_LOOP: Timer #%d à déclencher (ID=%d, repeating=%d, callback=%p)\n", 
                 timer_fire_count, it->id, it->repeating ? 1 : 0, (void*)it->callback);
          fflush(stdout);
          
          // Collect callback to fire later (outside the mutex)
          if (it->callback) {
            callbacks_to_fire.push_back({it->callback, it->userdata});
          }

          if (it->repeating && it->active) {
            it->next_fire =
                now +
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(it->interval_seconds));
            ++it;
          } else {
            it = g_timers.erase(it);
          }
        } else {
          ++it;
        }
      }
    }
    
    // Fire callbacks OUTSIDE the mutex to avoid deadlock
    for (const auto& cb_pair : callbacks_to_fire) {
      printf("[DEBUG]  HEADLESS_LOOP: Appel du callback %p...\n", (void*)cb_pair.first);
      fflush(stdout);
      cb_pair.first(cb_pair.second);
      printf("[DEBUG]  HEADLESS_LOOP: Callback terminé\n");
      fflush(stdout);
    }

    // Small sleep to prevent 100% CPU usage
    // 10ms is enough for 100Hz precision (we need ~20-30Hz for VU-meters)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  return 0;
}
