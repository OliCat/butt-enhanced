#include "headless_event_loop.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <mutex>
#include <queue>
#include <stdio.h>
#include <thread>
#include <vector>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

extern volatile sig_atomic_t g_shutdown_requested;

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
  return add_timer_internal(seconds, callback, userdata, true);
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
  g_running = true;

  while (g_running && !g_shutdown_requested) {
    auto now = std::chrono::steady_clock::now();

    // 1. Process Commands (Thread-safe tasks injected from outside)
    // The queue is not locked while a command runs: connecting may take a while,
    // and the web server must remain able to queue other commands.
    std::queue<Command> commands;
    {
      std::lock_guard<std::mutex> lock(g_command_mutex);
      std::swap(commands, g_command_queue);
    }
    while (!commands.empty()) {
      Command cmd = commands.front();
      commands.pop();
      if (cmd.callback) {
        cmd.callback(cmd.userdata);
      }
    }

    // 2. Process Timers
    // Collect callbacks to fire BEFORE calling them (to avoid deadlock)
    std::vector<std::pair<timer_callback_t, void*>> callbacks_to_fire;
    
    {
      std::lock_guard<std::mutex> lock(g_timer_mutex);
      
      for (auto it = g_timers.begin(); it != g_timers.end();) {
        if (!it->active) {
          it = g_timers.erase(it);
          continue;
        }

        if (now >= it->next_fire) {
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
      cb_pair.first(cb_pair.second);
    }

    // On macOS, running CFRunLoopRunInMode on the main thread processes
    // dispatch_get_main_queue(), CoreAudio device changes and TCC system permissions
#ifdef __APPLE__
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.010, false);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
  }

  return 0;
}
