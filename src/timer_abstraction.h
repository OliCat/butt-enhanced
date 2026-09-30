#ifndef TIMER_ABSTRACTION_H
#define TIMER_ABSTRACTION_H

#ifdef __cplusplus
extern "C" {
#endif

void butt_add_timeout(double seconds, void (*callback)(void *), void *userdata);
void butt_repeat_timeout(double seconds, void (*callback)(void *),
                         void *userdata);
void butt_remove_timeout(void (*callback)(void *));

#ifdef __cplusplus
}
#endif

#endif // TIMER_ABSTRACTION_H
