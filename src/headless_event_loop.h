#ifndef HEADLESS_EVENT_LOOP_H
#define HEADLESS_EVENT_LOOP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

/**
 * Timer callback function type
 * @param userdata User data passed when timer was created
 */
typedef void (*timer_callback_t)(void *userdata);

/**
 * Initialize the headless event loop
 * @return 0 on success, -1 on error
 */
int headless_event_loop_init(void);

/**
 * Run the main event loop (blocking)
 * This will return when shutdown is requested
 * @return 0 on normal shutdown, -1 on error
 */
int headless_event_loop_run(void);

/**
 * Request shutdown of the event loop
 * This will cause headless_event_loop_run() to return
 */
void headless_event_loop_shutdown(void);

/**
 * Add a one-shot timer
 * @param seconds Time in seconds before callback is fired
 * @param callback Function to call when timer fires
 * @param userdata User data to pass to callback
 * @return Timer ID (>0) on success, -1 on error
 */
int headless_add_timeout(double seconds, timer_callback_t callback,
                         void *userdata);

/**
 * Add a repeating timer
 * @param seconds Interval in seconds between callbacks
 * @param callback Function to call when timer fires
 * @param userdata User data to pass to callback
 * @return Timer ID (>0) on success, -1 on error
 */
int headless_add_repeating_timeout(double seconds, timer_callback_t callback,
                                   void *userdata);

/**
 * Remove a timer
 * @param timer_id Timer ID returned by headless_add_timeout()
 */
void headless_remove_timeout(int timer_id);

/**
 * Inject a command to be executed in the main event loop thread
 * (Equivalent to Fl::awake)
 * @param callback Function to call
 * @param userdata User data to pass to callback
 * @return 0 on success, -1 on error
 */
int headless_inject_command(timer_callback_t callback, void *userdata);

/**
 * Check if event loop is running
 * @return true if running, false otherwise
 */
bool headless_is_running(void);

#ifdef __cplusplus
}
#endif

#endif // HEADLESS_EVENT_LOOP_H
