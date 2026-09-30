# Migration Guide: FLTK-Free Headless Mode

## Overview
This guide explains how to migrate BUTT Enhanced from FLTK-dependent headless mode to a FLTK-free architecture.

## Goal
Remove all FLTK dependencies in headless mode (`-H` flag) while maintaining the same functionality via Web API.

---

## Architecture Changes

### Before (FLTK-dependent)
```cpp
if (g_headless_mode) {
    while (!g_shutdown_requested) {
        Fl::wait(0.1); // ❌ FLTK dependency
    }
}
```

### After (FLTK-free)
```cpp
if (g_headless_mode) {
    headless_event_loop_init();
    headless_event_loop_run(); // ✅ No FLTK
}
```

---

## Migration Steps

### Step 1: Replace Fl::wait() loop

**File: `src/butt.cpp`**

Find this code (around line 1180):
```cpp
if (g_headless_mode) {
  printf("BUTT: Running in HEADLESS mode. Control via Web API or Signal.\n");
  while (!g_shutdown_requested) {
    Fl::wait(0.1);
  }
  ret_gui = 0;
}
```

Replace with:
```cpp
if (g_headless_mode) {
  printf("BUTT: Running in HEADLESS mode. Control via Web API or Signal.\n");
  headless_event_loop_init();
  headless_event_loop_run();
  ret_gui = 0;
}
```

---

### Step 2: Replace Fl::add_timeout()

**File: `src/butt.cpp`**

Find all occurrences of `Fl::add_timeout()` and replace them:

#### Example 1: One-shot timer
**Before:**
```cpp
Fl::add_timeout(5, &display_rotate_timer);
```

**After:**
```cpp
headless_add_timeout(5.0, &display_rotate_timer, NULL);
```

#### Example 2: Repeating timer
**Before:**
```cpp
Fl::add_timeout(1, &stream_signal_timer);
```

**After:**
```cpp
headless_add_repeating_timeout(1.0, &stream_signal_timer, NULL);
```

---

### Step 3: Replace Fl::awake() calls

**File: `src/web_api.cpp`**

**Before:**
```cpp
static void handle_api_control(struct mg_connection *c, struct mg_http_message *hm) {
  // ...
  if (strcmp(cmd, "start_streaming") == 0) {
    if (!connected)
      Fl::awake(connect_on_main_thread, NULL); // ❌ FLTK dependency
  }
  // ...
}
```

**After:**
```cpp
static void handle_api_control(struct mg_connection *c, struct mg_http_message *hm) {
  // ...
  if (strcmp(cmd, "start_streaming") == 0) {
    if (!connected)
      connect_on_main_thread(NULL); // ✅ Direct call in headless mode
  }
  // ...
}
```

---

### Step 4: Update timer callbacks

**File: `src/port_audio.cpp`, `src/vu_meter.cpp`**

Timer callbacks must have the correct signature:

```cpp
// Correct signature
void vu_meter_timer(void *userdata) {
    // Timer logic here
}
```

---

### Step 5: Conditional compilation

**File: `src/port_audio.cpp`**

Use preprocessor directives to select the correct timer system:

```cpp
void vu_meter_start(void) {
#ifdef HEADLESS_MODE
    headless_add_timeout(0.01, &vu_meter_timer, NULL);
#else
    Fl::add_timeout(0.01, &vu_meter_timer);
#endif
}
```

---

## File Changes Summary

| File | Change Type | Description |
|------|-------------|-------------|
| `src/butt.cpp` | Modify | Replace `Fl::wait()` loop with `headless_event_loop_run()` |
| `src/butt.cpp` | Modify | Replace all `Fl::add_timeout()` calls |
| `src/web_api.cpp` | Modify | Replace `Fl::awake()` with direct calls |
| `src/port_audio.cpp` | Modify | Update timers |
| `src/vu_meter.cpp` | Modify | Update peak hold timers |
| `src/headless_event_loop.h` | New | Event loop interface |
| `src/headless_event_loop.cpp` | New | Event loop implementation |

---

## Testing

### Compile with headless mode
```bash
./configure CXXFLAGS="-DHEADLESS_MODE=1"
make clean
make -j4
```

### Test headless mode
```bash
./butt -H -c my_config.cfg
```

### Test Web API
```bash
# Start streaming
curl -X POST http://localhost:8080/api/control -d "command=start_streaming"

# Get status
curl http://localhost:8080/api/status
```

---

## Benefits

1. **FLTK-free**: No FLTK dependency in headless mode
2. **Smaller binary**: Reduced binary size
3. **Faster startup**: No GUI initialization overhead
4. **Simpler code**: Easier to understand and maintain
5. **Better for containers**: Ideal for Docker/cloud deployments

---

## Rollback Plan

If issues occur, rollback is simple:

1. Revert changes to `src/butt.cpp`
2. Remove `HEADLESS_MODE=1` flag from build
3. Recompile

---

## Next Steps

1. ✅ Implement `headless_event_loop` module
2. ⏳ Migrate timers in `src/butt.cpp`
3. ⏳ Migrate timers in `src/port_audio.cpp`
4. ⏳ Migrate timers in `src/vu_meter.cpp`
5. ⏳ Update `web_api.cpp` to remove `Fl::awake()`
6. ⏳ Test thoroughly
7. ⏳ Update build system to include new files

---

**Status**: Migration in progress
**Estimated effort**: 4-6 hours
**Risk level**: Medium
