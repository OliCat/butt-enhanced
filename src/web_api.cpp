#include <time.h>
#include "web_api.h"
#include "web_auth.h"
#include "../config.h"
#include "aes67_output.h"
#include "atom.h"
#include "butt.h"
#include "cJSON.h"
#include "cfg.h"
#include "headless_event_loop.h"
#include "mongoose.h"
#include "port_audio.h"
#include "stereo_tool.h"
#include "timer.h"
#include "vu_meter.h"
#include <FL/Fl.H>
#include <arpa/inet.h>
#include <dirent.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libgen.h>
#include <mach-o/dyld.h>
#endif

#include "FLTK/fl_callbacks.h"
#include "FLTK/fl_funcs.h"
#include "FLTK/flgui.h"

// Internal BUTT functions from fl_funcs.cpp
extern void connect_on_main_thread(void *userdata);
extern void disconnect_on_main_thread(void *userdata);
extern void start_record_on_main_thread(void *userdata);
extern void stop_record_on_main_thread(void *userdata);

// Atomic listener count and reconnect telemetry from fl_timer_funcs.cpp
extern atom_int_t g_listener_count;
extern atom_int_t g_reconnect_count;
extern atom_int_t g_is_reconnecting;

// Silence & signal detection states from port_audio.cpp
extern bool silence_detected;
extern bool signal_detected;

// Peak and instant dB levels from vu_meter.cpp
extern float left_peak_dB;
extern float right_peak_dB;
extern float left_instant_dB;
extern float right_instant_dB;

static float s_visual_silence_alert_sec = 10.0f;

static struct mg_mgr mgr;
static struct mg_connection *nc;
static bool running = false;
static pthread_t server_thread;

// Code d'accès, conservé d'un démarrage à l'autre (voir web_auth.h)
static char auth_token[WEB_TOKEN_MAX_LEN + 1] = {0};
static char auth_token_path[PATH_MAX] = {0};

static bool init_auth_token(void) {
  const char *env_token = getenv("BUTT_WEB_TOKEN");
  if (env_token && env_token[0] != '\0') {
    if (!web_token_is_valid(env_token)) {
      fprintf(stderr, "Web API: BUTT_WEB_TOKEN must be %d to %d printable "
                      "characters, without spaces\n",
              WEB_TOKEN_MIN_LEN, WEB_TOKEN_MAX_LEN);
      return false;
    }
    snprintf(auth_token, sizeof(auth_token), "%s", env_token);
    return true;
  }
  const char *home = getenv("HOME");
  snprintf(auth_token_path, sizeof(auth_token_path), "%s/.butt_web_token",
           home ? home : ".");
  return web_token_load_or_create(auth_token_path, auth_token,
                                  sizeof(auth_token));
}

const char *web_api_get_token(void) { return auth_token; }

static const char *get_executable_dir(void) {
  static char exe_dir[PATH_MAX] = {0};
  static bool initialized = false;
  if (initialized)
    return exe_dir;

#ifdef __APPLE__
  char exe_path[PATH_MAX] = {0};
  uint32_t size = sizeof(exe_path);
  if (_NSGetExecutablePath(exe_path, &size) == 0) {
    char resolved[PATH_MAX] = {0};
    const char *src = realpath(exe_path, resolved) ? resolved : exe_path;
    char *copy = strdup(src);
    if (copy) {
      snprintf(exe_dir, sizeof(exe_dir), "%s", dirname(copy));
      free(copy);
    }
  }
#elif defined(__linux__)
  char exe_path[PATH_MAX] = {0};
  ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
  if (len > 0) {
    exe_path[len] = '\0';
    char *slash = strrchr(exe_path, '/');
    if (slash)
      *slash = '\0';
    snprintf(exe_dir, sizeof(exe_dir), "%s", exe_path);
  }
#endif
  initialized = true;
  return exe_dir;
}

static uint64_t g_last_preset_scan_ms = 0;

// UI synchronization callbacks executed on the main GUI/headless thread
static void switch_audio_device_on_main_thread(void *userdata) {
  int idx = (int)(intptr_t)userdata;
  if (cfg.audio.pcm_list && idx >= 0 && idx < cfg.audio.dev_count &&
      cfg.audio.pcm_list[idx]) {
    snd_lock_shared_state();
    cfg.audio.dev_num = idx;
    if (cfg.audio.dev_name)
      free(cfg.audio.dev_name);
    cfg.audio.dev_name = strdup(cfg.audio.pcm_list[idx]->name);
    snd_unlock_shared_state();
    if (cfg.audio.pcm_list[idx]->num_of_channels > 1 &&
        cfg.audio.left_ch == 1 && cfg.audio.right_ch == 1) {
      cfg.audio.left_ch = 1;
      cfg.audio.right_ch = 2;
    }
    if (!g_headless_mode) {
      update_samplerates_list();
    }
    if (snd_reopen_streams() != 0)
      snd_source_set_missing(true); // source_watch_timer() will retry
    if (!g_headless_mode && fl_g) {
      if (fl_g->choice_cfg_dev) {
        fl_g->choice_cfg_dev->value(idx);
      }
      update_channel_lists();
    }
    cfg_write_file(NULL);
  }
}

static void switch_server_on_main_thread(void *userdata) {
  int idx = (int)(intptr_t)userdata;
  if (idx >= 0 && idx < cfg.main.num_of_srv) {
    cfg.selected_srv = idx;
    if (cfg.srv && cfg.srv[idx] && cfg.srv[idx]->name) {
      snd_lock_shared_state();
      cfg.main.srv =
          (char *)realloc(cfg.main.srv, strlen(cfg.srv[idx]->name) + 1);
      if (cfg.main.srv) {
        strcpy(cfg.main.srv, cfg.srv[idx]->name);
      }
      snd_unlock_shared_state();
    }
    if (!g_headless_mode && fl_g && fl_g->choice_cfg_act_srv) {
      fl_g->choice_cfg_act_srv->value(idx);
      choice_cfg_act_srv_cb();
    }
    cfg_write_file(NULL);
  }
}

static void update_st_ui_on_main_thread(void *userdata) {
  (void)userdata;
  if (!g_headless_mode && fl_g) {
    if (fl_g->check_stereo_tool_stream)
      fl_g->check_stereo_tool_stream->value(cfg.stereo_tool.enabled_stream);
    if (fl_g->check_stereo_tool_record)
      fl_g->check_stereo_tool_record->value(cfg.stereo_tool.enabled_rec);
  }
}

static void update_aes67_ui_on_main_thread(void *userdata) {
  (void)userdata;
  if (!g_headless_mode && fl_g) {
    if (fl_g->check_aes67_enable)
      fl_g->check_aes67_enable->value(cfg.aes67.active);
    if (fl_g->input_aes67_ip && cfg.aes67.ip)
      fl_g->input_aes67_ip->value(cfg.aes67.ip);
    if (fl_g->input_aes67_port && cfg.aes67.port > 0)
      fl_g->input_aes67_port->value(cfg.aes67.port);
  }
}

// ---------------------------------------------------------------------------
// Commands that mutate cfg / audio-processing state. They are executed on the
// main thread (FLTK or headless loop) to avoid data races with the HTTP thread.
// Payloads are heap-allocated by the HTTP thread and freed by the callback.
// ---------------------------------------------------------------------------
struct st_toggle_cmd {
  bool is_stream;
  int enable; // -1 = toggle
};

struct st_preset_cmd {
  bool is_stream;
  char *path;
};

struct aes67_cfg_cmd {
  char ip[64];
  int port;
};

struct silence_cfg_cmd {
  float threshold_db;    // positive dB value stored in cfg.audio.silence_level (e.g. 50.0 for -50 dB)
  float alert_delay_sec; // visual alert delay in seconds
};

static void dispatch_to_main_thread(void (*cb)(void *), void *data) {
  if (g_headless_mode)
    headless_inject_command(cb, data);
  else
    Fl::awake(cb, data);
}

static void toggle_stereotool_on_main_thread(void *userdata) {
  st_toggle_cmd *c = (st_toggle_cmd *)userdata;
  if (!c)
    return;

  int *enabled =
      c->is_stream ? &cfg.stereo_tool.enabled_stream : &cfg.stereo_tool.enabled_rec;
  stereo_tool_t *st = c->is_stream ? &st_stream : &st_record;
  char *preset = c->is_stream ? cfg.stereo_tool.preset_file_stream
                              : cfg.stereo_tool.preset_file_rec;

  int new_val = (c->enable < 0) ? !*enabled : c->enable;
  *enabled = new_val;

  if (new_val) {
    if (!st->instance) {
      stereo_tool_create_instance(
          st, cfg.stereo_tool.license_key,
          cfg.audio.samplerate ? cfg.audio.samplerate : 48000, 2);
    }
    if (preset)
      stereo_tool_load_preset(st, preset);
    st->status = STEREO_TOOL_ENABLED;
  } else {
    st->status = STEREO_TOOL_DISABLED;
  }

  free(c);
  update_st_ui_on_main_thread(NULL);
  cfg_write_file(NULL);
}

static void load_st_preset_on_main_thread(void *userdata) {
  st_preset_cmd *c = (st_preset_cmd *)userdata;
  if (!c)
    return;

  char **slot = c->is_stream ? &cfg.stereo_tool.preset_file_stream
                             : &cfg.stereo_tool.preset_file_rec;
  stereo_tool_t *st = c->is_stream ? &st_stream : &st_record;

  snd_lock_shared_state();
  free(*slot);
  *slot = c->path; // ownership transferred
  snd_unlock_shared_state();
  if (st->instance && *slot && strlen(*slot) > 0)
    stereo_tool_load_preset(st, *slot);

  g_last_preset_scan_ms = 0; // force preset cache refresh
  free(c);
  cfg_write_file(NULL);
}

static void toggle_aes67_on_main_thread(void *userdata) {
  int enable = (int)(intptr_t)userdata; // -1 = toggle
  int new_val = (enable < 0) ? !cfg.aes67.active : enable;
  cfg.aes67.active = new_val;

  aes67_output_t *aes = aes67_output_get_global_instance();
  if (aes) {
    if (new_val)
      aes67_output_enable(aes);
    else
      aes67_output_disable(aes);
  }
  update_aes67_ui_on_main_thread(NULL);
  cfg_write_file(NULL);
}

static void set_aes67_config_on_main_thread(void *userdata) {
  aes67_cfg_cmd *c = (aes67_cfg_cmd *)userdata;
  if (!c)
    return;

  snd_lock_shared_state();
  if (cfg.aes67.ip)
    free(cfg.aes67.ip);
  cfg.aes67.ip = strdup(c->ip);
  snd_unlock_shared_state();
  cfg.aes67.port = c->port;

  aes67_output_t *aes = aes67_output_get_global_instance();
  if (aes) {
    aes67_output_set_destination(aes, c->ip, c->port);
  }

  free(c);
  update_aes67_ui_on_main_thread(NULL);
  cfg_write_file(NULL);
}

static void toggle_aes67_ptp_on_main_thread(void *userdata) {
  int enable = (int)(intptr_t)userdata; // -1 = toggle
  int new_val = (enable < 0) ? !cfg.aes67.ptp : enable;
  cfg.aes67.ptp = new_val;

  aes67_output_t *aes = aes67_output_get_global_instance();
  if (aes) {
    aes67_output_set_ptp_enabled(aes, new_val != 0);
  }
  if (!g_headless_mode && fl_g && fl_g->check_aes67_ptp) {
    fl_g->check_aes67_ptp->value(new_val);
  }
  cfg_write_file(NULL);
}

static void set_silence_config_on_main_thread(void *userdata) {
  silence_cfg_cmd *c = (silence_cfg_cmd *)userdata;
  if (!c)
    return;

  if (c->threshold_db >= 10.0f && c->threshold_db <= 90.0f) {
    cfg.audio.silence_level = c->threshold_db;
  }
  if (c->alert_delay_sec >= 1.0f && c->alert_delay_sec <= 300.0f) {
    s_visual_silence_alert_sec = c->alert_delay_sec;
    cfg.main.silence_threshold = c->alert_delay_sec;
  }

  free(c);
  cfg_write_file(NULL);
}

static void toggle_auto_reconnect_on_main_thread(void *userdata) {
  int enable = (int)(intptr_t)userdata; // -1 = toggle
  int new_val = (enable < 0) ? !cfg.main.force_reconnecting : enable;
  cfg.main.force_reconnecting = new_val;
  if (!g_headless_mode && fl_g && fl_g->check_cfg_connect) {
    // Keep config saved
  }
  cfg_write_file(NULL);
}

static void add_preset_if_unique(cJSON *arr, const char *name,
                                 const char *path) {
  int size = cJSON_GetArraySize(arr);
  for (int i = 0; i < size; i++) {
    cJSON *item = cJSON_GetArrayItem(arr, i);
    cJSON *p = cJSON_GetObjectItem(item, "path");
    cJSON *n = cJSON_GetObjectItem(item, "name");
    if ((p && p->valuestring && strcmp(p->valuestring, path) == 0) ||
        (n && n->valuestring && strcmp(n->valuestring, name) == 0)) {
      return;
    }
  }
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "name", name);
  cJSON_AddStringToObject(item, "path", path);
  cJSON_AddItemToArray(arr, item);
}

static void scan_presets_dir(cJSON *arr, const char *dir_path) {
  DIR *dir = opendir(dir_path);
  if (!dir)
    return;

  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    if (entry->d_name[0] == '.')
      continue;
    size_t len = strlen(entry->d_name);
    if (len > 4 && (strcasecmp(entry->d_name + len - 4, ".sts") == 0)) {
      char full_path[1024];
      snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, entry->d_name);
      add_preset_if_unique(arr, entry->d_name, full_path);
    }
  }
  closedir(dir);
}

static void populate_presets_array(cJSON *arr) {
  static cJSON *s_cached_presets = NULL;
  uint64_t now = mg_millis();

  if (!s_cached_presets || (now - g_last_preset_scan_ms) >= 5000) {
    if (s_cached_presets)
      cJSON_Delete(s_cached_presets);
    s_cached_presets = cJSON_CreateArray();
    g_last_preset_scan_ms = now;

    // 1. Bundle macOS / executable relative presets
    const char *exe_dir = get_executable_dir();
    if (exe_dir && exe_dir[0] != '\0') {
      char bundle_presets[PATH_MAX];
      snprintf(bundle_presets, sizeof(bundle_presets), "%s/../Resources/presets",
               exe_dir);
      scan_presets_dir(s_cached_presets, bundle_presets);
      snprintf(bundle_presets, sizeof(bundle_presets), "%s/presets", exe_dir);
      scan_presets_dir(s_cached_presets, bundle_presets);
    }

    // 2. Current working directory presets/
    scan_presets_dir(s_cached_presets, "./presets");
    scan_presets_dir(s_cached_presets, "presets");

    // 3. ~/.butt/presets/ and ~/.butt
    const char *home = getenv("HOME");
    if (home) {
      char user_presets[1024];
      snprintf(user_presets, sizeof(user_presets), "%s/.butt/presets", home);
      scan_presets_dir(s_cached_presets, user_presets);
      snprintf(user_presets, sizeof(user_presets), "%s/.butt", home);
      scan_presets_dir(s_cached_presets, user_presets);
    }

    // 4. Linux system share presets
    scan_presets_dir(s_cached_presets, "/usr/share/butt/presets");

    // 5. Current active stream/rec presets
    if (cfg.stereo_tool.preset_file_stream &&
        strlen(cfg.stereo_tool.preset_file_stream) > 0) {
      const char *base = strrchr(cfg.stereo_tool.preset_file_stream, '/');
      base = base ? base + 1 : cfg.stereo_tool.preset_file_stream;
      add_preset_if_unique(s_cached_presets, base,
                           cfg.stereo_tool.preset_file_stream);
    }
    if (cfg.stereo_tool.preset_file_rec &&
        strlen(cfg.stereo_tool.preset_file_rec) > 0) {
      const char *base = strrchr(cfg.stereo_tool.preset_file_rec, '/');
      base = base ? base + 1 : cfg.stereo_tool.preset_file_rec;
      add_preset_if_unique(s_cached_presets, base,
                           cfg.stereo_tool.preset_file_rec);
    }
  }

  int count = cJSON_GetArraySize(s_cached_presets);
  for (int i = 0; i < count; i++) {
    cJSON *item = cJSON_GetArrayItem(s_cached_presets, i);
    if (item) {
      cJSON_AddItemToArray(arr, cJSON_Duplicate(item, 1));
    }
  }
}

static void cancel_wait_on_main_thread(void *userdata) {
  (void)userdata;
  cancel_connect_cb(NULL);
}

static char *build_status_json(void);

static char *get_status_json(void) {
  snd_lock_shared_state();
  char *json = build_status_json();
  snd_unlock_shared_state();
  return json;
}

static char *build_status_json(void) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "streaming", streaming);
  cJSON_AddBoolToObject(root, "connected", connected);
  cJSON_AddBoolToObject(root, "recording", recording);

  float stream_sec = connected ? timer_get_elapsed_time(&stream_timer) : 0.0f;
  float rec_sec = recording ? timer_get_elapsed_time(&rec_timer) : 0.0f;
  cJSON_AddNumberToObject(root, "stream_seconds", stream_sec);
  cJSON_AddNumberToObject(root, "rec_seconds", rec_sec);
  cJSON_AddNumberToObject(root, "kbytes_sent", kbytes_sent);
  cJSON_AddNumberToObject(root, "kbytes_written", kbytes_written);

  int listeners = atom_get_int(&g_listener_count);
  cJSON_AddNumberToObject(root, "listeners", listeners >= 0 ? listeners : 0);

  // Santé du flux Icecast & Débit effectif temps réel
  static uint64_t s_last_rate_ms = 0;
  static double s_last_kbytes = 0.0;
  static double s_effective_kbps = 0.0;
  uint64_t now_ms = mg_millis();

  if (connected) {
    if (s_last_rate_ms == 0 || kbytes_sent < s_last_kbytes) {
      s_last_rate_ms = now_ms;
      s_last_kbytes = kbytes_sent;
      s_effective_kbps = (double)(cfg.audio.bitrate ? cfg.audio.bitrate : 128);
    } else if (now_ms - s_last_rate_ms >= 1000) {
      double dt_s = (double)(now_ms - s_last_rate_ms) / 1000.0;
      double dkb = kbytes_sent - s_last_kbytes;
      double inst_kbps = (dkb * 8.0) / dt_s;
      s_effective_kbps = (0.4 * inst_kbps) + (0.6 * s_effective_kbps);
      s_last_rate_ms = now_ms;
      s_last_kbytes = kbytes_sent;
    }
  } else {
    s_last_rate_ms = 0;
    s_last_kbytes = 0.0;
    s_effective_kbps = 0.0;
  }

  bool is_reconnecting =
      (try_to_connect != 0) || (atom_get_int(&g_is_reconnecting) != 0);
  int reconnect_cnt = atom_get_int(&g_reconnect_count);

  cJSON *health_obj = cJSON_AddObjectToObject(root, "stream_health");
  cJSON_AddBoolToObject(health_obj, "connected", connected);
  cJSON_AddBoolToObject(health_obj, "reconnecting", is_reconnecting);
  cJSON_AddBoolToObject(health_obj, "auto_reconnect",
                        cfg.main.force_reconnecting != 0);
  cJSON_AddNumberToObject(health_obj, "reconnect_delay_sec",
                          cfg.main.reconnect_delay > 0 ? cfg.main.reconnect_delay
                                                       : 1);
  cJSON_AddNumberToObject(health_obj, "reconnect_count", reconnect_cnt);
  cJSON_AddNumberToObject(health_obj, "target_kbps",
                          cfg.audio.bitrate ? cfg.audio.bitrate : 128);
  cJSON_AddNumberToObject(health_obj, "effective_kbps", s_effective_kbps);
  cJSON_AddNumberToObject(health_obj, "uptime_seconds", stream_sec);
  cJSON_AddNumberToObject(health_obj, "kbytes_sent", kbytes_sent);

  // Détecteur de silence visuel (Blanc Antenne)
  static uint64_t s_silence_start_ms = 0;
  static bool s_silence_cfg_init = false;
  if (!s_silence_cfg_init) {
    if (cfg.main.silence_threshold >= 1.0f &&
        cfg.main.silence_threshold <= 300.0f) {
      s_visual_silence_alert_sec = cfg.main.silence_threshold;
    }
    s_silence_cfg_init = true;
  }

  float silence_level_pos =
      (cfg.audio.silence_level > 0.0f) ? cfg.audio.silence_level : 50.0f;
  float silence_thresh_db = -silence_level_pos;
  float max_inst_db =
      (left_instant_dB > right_instant_dB) ? left_instant_dB : right_instant_dB;
  bool is_silent_now = silence_detected || (max_inst_db < silence_thresh_db);

  double silence_dur_sec = 0.0;
  if (is_silent_now) {
    if (s_silence_start_ms == 0) {
      s_silence_start_ms = now_ms;
    }
    silence_dur_sec = (double)(now_ms - s_silence_start_ms) / 1000.0;
  } else {
    s_silence_start_ms = 0;
    silence_dur_sec = 0.0;
  }

  bool silence_alarm =
      (silence_dur_sec >= (double)s_visual_silence_alert_sec);

  cJSON *sil_obj = cJSON_AddObjectToObject(root, "silence");
  cJSON_AddBoolToObject(sil_obj, "detected", is_silent_now);
  cJSON_AddBoolToObject(sil_obj, "alarm", silence_alarm);
  cJSON_AddNumberToObject(sil_obj, "duration_seconds", silence_dur_sec);
  cJSON_AddNumberToObject(sil_obj, "threshold_db", silence_thresh_db);
  cJSON_AddNumberToObject(sil_obj, "alert_delay_seconds",
                          s_visual_silence_alert_sec);
  cJSON_AddBoolToObject(sil_obj, "auto_stop_enabled",
                        cfg.main.silence_detection != 0);

  // VU meters
  cJSON *vu = cJSON_AddObjectToObject(root, "vu");
  cJSON_AddNumberToObject(vu, "left", left_instant_dB);
  cJSON_AddNumberToObject(vu, "right", right_instant_dB);
  cJSON_AddNumberToObject(vu, "left_peak", left_peak_dB);
  cJSON_AddNumberToObject(vu, "right_peak", right_peak_dB);

  // Server info & list
  cJSON *srv_obj = cJSON_AddObjectToObject(root, "server");
  cJSON_AddNumberToObject(srv_obj, "selected_index", cfg.selected_srv);
  if (cfg.srv && cfg.main.num_of_srv > cfg.selected_srv &&
      cfg.srv[cfg.selected_srv]) {
    cJSON_AddStringToObject(
        srv_obj, "name",
        cfg.srv[cfg.selected_srv]->name ? cfg.srv[cfg.selected_srv]->name
                                        : "Unnamed Server");
    cJSON_AddStringToObject(
        srv_obj, "addr",
        cfg.srv[cfg.selected_srv]->addr ? cfg.srv[cfg.selected_srv]->addr : "");
    cJSON_AddNumberToObject(srv_obj, "port", cfg.srv[cfg.selected_srv]->port);
    cJSON_AddStringToObject(
        srv_obj, "mount",
        cfg.srv[cfg.selected_srv]->mount ? cfg.srv[cfg.selected_srv]->mount
                                         : "");
    const char *type_str = "ICECAST";
    if (cfg.srv[cfg.selected_srv]->type == SHOUTCAST)
      type_str = "SHOUTCAST";
    else if (cfg.srv[cfg.selected_srv]->type == WEBRTC)
      type_str = "WEBRTC";
    else if (cfg.srv[cfg.selected_srv]->type == RADIOCO)
      type_str = "RADIOCO";
    cJSON_AddStringToObject(srv_obj, "type", type_str);
  } else {
    cJSON_AddStringToObject(srv_obj, "name", "None");
    cJSON_AddStringToObject(srv_obj, "addr", "");
    cJSON_AddNumberToObject(srv_obj, "port", 0);
    cJSON_AddStringToObject(srv_obj, "mount", "");
    cJSON_AddStringToObject(srv_obj, "type", "NONE");
  }

  cJSON *srv_list = cJSON_AddArrayToObject(srv_obj, "list");
  if (cfg.srv) {
    for (int i = 0; i < cfg.main.num_of_srv; i++) {
      if (cfg.srv[i]) {
        cJSON *s = cJSON_CreateObject();
        cJSON_AddNumberToObject(s, "index", i);
        cJSON_AddStringToObject(s, "name",
                                cfg.srv[i]->name ? cfg.srv[i]->name : "");
        cJSON_AddStringToObject(s, "addr",
                                cfg.srv[i]->addr ? cfg.srv[i]->addr : "");
        cJSON_AddNumberToObject(s, "port", cfg.srv[i]->port);
        cJSON_AddStringToObject(s, "mount",
                                cfg.srv[i]->mount ? cfg.srv[i]->mount : "");
        const char *t_str = "ICECAST";
        if (cfg.srv[i]->type == SHOUTCAST)
          t_str = "SHOUTCAST";
        else if (cfg.srv[i]->type == WEBRTC)
          t_str = "WEBRTC";
        else if (cfg.srv[i]->type == RADIOCO)
          t_str = "RADIOCO";
        cJSON_AddStringToObject(s, "type", t_str);
        cJSON_AddItemToArray(srv_list, s);
      }
    }
  }

  // Audio Device Info & Available Devices
  cJSON *audio_obj = cJSON_AddObjectToObject(root, "audio");
  bool source_missing = snd_source_is_missing();
  cJSON_AddNumberToObject(audio_obj, "selected_index",
                          source_missing ? -1 : cfg.audio.dev_num);
  cJSON_AddBoolToObject(audio_obj, "source_missing", source_missing);
  cJSON_AddBoolToObject(audio_obj, "stream_waiting", stream_waits_for_source());
  cJSON_AddBoolToObject(audio_obj, "record_waiting", record_waits_for_source());
  cJSON_AddStringToObject(
      audio_obj, "device_name",
      cfg.audio.dev_name ? cfg.audio.dev_name : "Default Input");
  cJSON_AddNumberToObject(audio_obj, "samplerate",
                          cfg.audio.samplerate ? cfg.audio.samplerate : 48000);
  cJSON_AddNumberToObject(audio_obj, "bitrate",
                          cfg.audio.bitrate ? cfg.audio.bitrate : 128);
  cJSON_AddStringToObject(audio_obj, "codec",
                          cfg.audio.codec ? cfg.audio.codec : "MP3");

  cJSON *dev_list = cJSON_AddArrayToObject(audio_obj, "devices");
  if (cfg.audio.pcm_list) {
    for (int i = 0; i < cfg.audio.dev_count; i++) {
      if (cfg.audio.pcm_list[i]) {
        cJSON *d = cJSON_CreateObject();
        cJSON_AddNumberToObject(d, "index", i);
        cJSON_AddStringToObject(d, "name",
                                cfg.audio.pcm_list[i]->name
                                    ? cfg.audio.pcm_list[i]->name
                                    : "");
        cJSON_AddNumberToObject(d, "channels",
                                cfg.audio.pcm_list[i]->num_of_channels);
        cJSON_AddNumberToObject(d, "dev_id", cfg.audio.pcm_list[i]->dev_id);
        cJSON_AddItemToArray(dev_list, d);
      }
    }
  }

  // StereoTool
  cJSON *st = cJSON_AddObjectToObject(root, "stereo_tool");
  bool st_avail = stereo_tool_is_available();
  cJSON_AddBoolToObject(st, "available", st_avail);
  cJSON_AddStringToObject(
      st, "version",
      stereo_tool_get_version_string() ? stereo_tool_get_version_string()
                                       : "N/A");
  cJSON_AddBoolToObject(st, "license_valid",
                        st_stream.license_valid || st_record.license_valid);
  cJSON_AddBoolToObject(st, "stream_enabled",
                        cfg.stereo_tool.enabled_stream != 0);
  cJSON_AddBoolToObject(st, "rec_enabled", cfg.stereo_tool.enabled_rec != 0);
  cJSON_AddStringToObject(
      st, "stream_preset",
      cfg.stereo_tool.preset_file_stream ? cfg.stereo_tool.preset_file_stream
                                         : "");
  cJSON_AddStringToObject(
      st, "rec_preset",
      cfg.stereo_tool.preset_file_rec ? cfg.stereo_tool.preset_file_rec : "");
  cJSON_AddNumberToObject(
      st, "latency_ms",
      stereo_tool_get_latency_ms(
          &st_stream, cfg.audio.samplerate ? cfg.audio.samplerate : 48000));

  cJSON *presets_arr = cJSON_AddArrayToObject(st, "available_presets");
  populate_presets_array(presets_arr);

  // AES67 Output
  double bh_ppm, bh_reserve_ms;
  unsigned bh_underruns;
  if (snd_get_blackhole_status(&bh_ppm, &bh_reserve_ms, &bh_underruns)) {
    cJSON *bh_obj = cJSON_AddObjectToObject(root, "blackhole");
    cJSON_AddNumberToObject(bh_obj, "clock_ppm", round(bh_ppm * 10) / 10);
    cJSON_AddNumberToObject(bh_obj, "reserve_ms", round(bh_reserve_ms));
    cJSON_AddNumberToObject(bh_obj, "underruns", bh_underruns);
  }

  cJSON *aes_obj = cJSON_AddObjectToObject(root, "aes67");
  aes67_output_t *aes_inst = aes67_output_get_global_instance();
  bool aes_active = aes_inst && aes67_output_is_active(aes_inst);
  const char *aes_ip = (cfg.aes67.ip && strlen(cfg.aes67.ip) > 0)
                           ? cfg.aes67.ip
                           : "239.69.145.58";
  int aes_port = cfg.aes67.port ? cfg.aes67.port : 5004;
  bool is_mcast = aes67_is_multicast_ip(aes_ip);
  cJSON_AddBoolToObject(aes_obj, "active", aes_active);
  cJSON_AddStringToObject(aes_obj, "destination_ip", aes_ip);
  cJSON_AddNumberToObject(aes_obj, "destination_port", aes_port);
  cJSON_AddBoolToObject(aes_obj, "multicast", is_mcast);
  cJSON_AddNumberToObject(aes_obj, "sample_rate",
                          cfg.audio.samplerate ? cfg.audio.samplerate : 48000);
  cJSON_AddNumberToObject(aes_obj, "channels", 2);
  cJSON_AddNumberToObject(
      aes_obj, "bit_depth",
      (aes_inst && aes_inst->initialized) ? aes_inst->config.bit_depth : 24);
  cJSON_AddNumberToObject(aes_obj, "ttl", cfg.aes67.ttl);
  cJSON_AddNumberToObject(aes_obj, "dscp", cfg.aes67.dscp);
  cJSON_AddBoolToObject(aes_obj, "ptp_enabled", cfg.aes67.ptp != 0);
  cJSON_AddBoolToObject(aes_obj, "sap_enabled", cfg.aes67.sap != 0);
  cJSON_AddNumberToObject(aes_obj, "packets_sent",
                          aes_inst ? (double)aes_inst->packets_sent : 0);
  cJSON_AddNumberToObject(aes_obj, "bytes_sent",
                          aes_inst ? (double)aes_inst->bytes_sent : 0);
  cJSON_AddNumberToObject(aes_obj, "send_errors",
                          aes_inst ? (double)aes_inst->send_errors : 0);
  cJSON_AddNumberToObject(aes_obj, "rb_underruns",
                          aes_inst ? (double)aes_inst->rb_underruns : 0);
  cJSON_AddNumberToObject(aes_obj, "rb_drops",
                          aes_inst ? (double)aes_inst->rb_drops : 0);
  cJSON_AddNumberToObject(aes_obj, "clock_ppm",
                          aes_inst ? round(aes_inst->clock_ppm * 10) / 10 : 0);
  cJSON_AddNumberToObject(
      aes_obj, "buffer_min_ms",
      aes_inst ? round(aes_inst->buffer_min_ms * 10) / 10 : 0);
  if (aes_inst && aes_inst->last_send_error_s > 0) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    cJSON_AddNumberToObject(aes_obj, "last_send_error_age_s",
                            (double)now.tv_sec -
                                floor(aes_inst->last_send_error_s));
    cJSON_AddStringToObject(aes_obj, "last_send_error",
                            strerror(aes_inst->last_errno));
  }
  cJSON_AddNumberToObject(aes_obj, "pps",
                          (aes_inst && aes_active) ? aes_inst->current_pps : 0);
  cJSON_AddNumberToObject(
      aes_obj, "bitrate_kbps",
      (aes_inst && aes_active) ? aes_inst->current_kbps : 0);
  cJSON_AddNumberToObject(aes_obj, "jitter_us",
                          aes_inst ? aes_inst->jitter_us : 0);
  cJSON_AddNumberToObject(aes_obj, "last_interval_us",
                          aes_inst ? aes_inst->last_interval_us : 0);
  cJSON_AddBoolToObject(
      aes_obj, "ptp_synchronized",
      (aes_inst && ptp_is_synchronized(&aes_inst->ptp_state)));
  cJSON_AddNumberToObject(
      aes_obj, "ptp_offset_ns",
      aes_inst ? (double)ptp_get_offset_from_master(&aes_inst->ptp_state) : 0);
  cJSON_AddNumberToObject(
      aes_obj, "ptp_sync_count",
      aes_inst ? (double)aes_inst->ptp_state.sync_count : 0);
  char ptp_id_str[32] = "0x0000000000000000";
  if (aes_inst && aes_inst->ptp_state.initialized) {
    snprintf(ptp_id_str, sizeof(ptp_id_str), "0x%016llX",
             (unsigned long long)aes_inst->ptp_state.config.local_clock_id);
  }
  cJSON_AddStringToObject(aes_obj, "ptp_clock_id", ptp_id_str);
  const char *sdp_str = aes_inst ? aes67_output_get_sdp(aes_inst) : NULL;
  cJSON_AddStringToObject(aes_obj, "sdp", sdp_str ? sdp_str : "");

  char *json_str = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return json_str;
}

// Répond 401 ou 403 si la requête n'est pas autorisée
static bool check_access(struct mg_connection *c, struct mg_http_message *hm) {
  switch (web_check_access(c, hm, auth_token)) {
  case WEB_ACCESS_OK:
    return true;
  case WEB_ACCESS_NEED_TOKEN:
    mg_http_reply(c, 401,
                  "Content-Type: application/json\r\n"
                  "Cache-Control: no-store\r\n"
                  "WWW-Authenticate: Bearer realm=\"BUTT Web API\"\r\n",
                  "{\"error\": \"Unauthorized\", \"message\": \"Access code "
                  "required\"}");
    return false;
  default:
    mg_http_reply(c, 403,
                  "Content-Type: application/json\r\n"
                  "Cache-Control: no-store\r\n",
                  "{\"error\": \"Forbidden\", \"message\": \"Host or origin "
                  "not allowed\"}");
    return false;
  }
}

static const char *security_headers =
    "Content-Type: application/json\r\n"
    "Cache-Control: no-store\r\n"
    "X-Content-Type-Options: nosniff\r\n";

static void handle_api_status(struct mg_connection *c,
                              struct mg_http_message *hm) {
  (void)hm;
  char *json_str = get_status_json();
  mg_http_reply(c, 200, security_headers, "%s", json_str);
  free(json_str);
}

static void handle_api_control(struct mg_connection *c,
                               struct mg_http_message *hm) {
  char cmd[64] = {0};
  mg_http_get_var(&hm->body, "command", cmd, sizeof(cmd));
  if (cmd[0] == '\0') {
    mg_http_get_var(&hm->body, "cmd", cmd, sizeof(cmd));
  }

  bool success = true;
  static bool ask_false = false;

  if (strcmp(cmd, "start_streaming") == 0) {
    if (!connected) {
      if (g_headless_mode)
        headless_inject_command(connect_on_main_thread, NULL);
      else
        Fl::awake(connect_on_main_thread, NULL);
    }
  } else if (strcmp(cmd, "stop_streaming") == 0) {
    if (connected) {
      if (g_headless_mode)
        headless_inject_command(disconnect_on_main_thread, &ask_false);
      else
        Fl::awake(disconnect_on_main_thread, &ask_false);
    } else {
      // At once: the main thread may be busy trying to connect
      request_connect_cancel();
      dispatch_to_main_thread(cancel_wait_on_main_thread, NULL);
    }
  } else if (strcmp(cmd, "start_recording") == 0) {
    if (!recording) {
      if (g_headless_mode)
        headless_inject_command(start_record_on_main_thread, &ask_false);
      else
        Fl::awake(start_record_on_main_thread, &ask_false);
    }
  } else if (strcmp(cmd, "stop_recording") == 0) {
    if (recording) {
      if (g_headless_mode)
        headless_inject_command(stop_record_on_main_thread, &ask_false);
      else
        Fl::awake(stop_record_on_main_thread, &ask_false);
    } else {
      cancel_record_wait();
    }
  } else if (strcmp(cmd, "emergency_stop") == 0) {
    cancel_record_wait();
    if (!connected) {
      request_connect_cancel();
      dispatch_to_main_thread(cancel_wait_on_main_thread, NULL);
    }
    if (connected) {
      if (g_headless_mode)
        headless_inject_command(disconnect_on_main_thread, &ask_false);
      else
        Fl::awake(disconnect_on_main_thread, &ask_false);
    }
    if (recording) {
      if (g_headless_mode)
        headless_inject_command(stop_record_on_main_thread, &ask_false);
      else
        Fl::awake(stop_record_on_main_thread, &ask_false);
    }
  } else if (strcmp(cmd, "select_server") == 0) {
    char idx_str[32] = {0};
    mg_http_get_var(&hm->body, "index", idx_str, sizeof(idx_str));
    if (idx_str[0] == '\0') {
      mg_http_get_var(&hm->body, "server_index", idx_str, sizeof(idx_str));
    }
    int new_idx = atoi(idx_str);
    if (!connected && new_idx >= 0 && new_idx < cfg.main.num_of_srv) {
      if (g_headless_mode)
        headless_inject_command(switch_server_on_main_thread,
                                (void *)(intptr_t)new_idx);
      else
        Fl::awake(switch_server_on_main_thread, (void *)(intptr_t)new_idx);
      success = true;
    } else {
      success = false;
    }
  } else if (strcmp(cmd, "select_audio_device") == 0) {
    char idx_str[32] = {0};
    mg_http_get_var(&hm->body, "index", idx_str, sizeof(idx_str));
    if (idx_str[0] == '\0') {
      mg_http_get_var(&hm->body, "device_index", idx_str, sizeof(idx_str));
    }
    int new_idx = atoi(idx_str);
    if (!connected && new_idx >= 0 && new_idx < cfg.audio.dev_count) {
      if (g_headless_mode)
        headless_inject_command(switch_audio_device_on_main_thread,
                                (void *)(intptr_t)new_idx);
      else
        Fl::awake(switch_audio_device_on_main_thread,
                  (void *)(intptr_t)new_idx);
      success = true;
    } else {
      success = false;
    }
  } else if (strcmp(cmd, "toggle_stereotool") == 0) {
    char target[32] = {0};
    char enable_str[16] = {0};
    mg_http_get_var(&hm->body, "target", target, sizeof(target));
    mg_http_get_var(&hm->body, "enable", enable_str, sizeof(enable_str));

    st_toggle_cmd *c = (st_toggle_cmd *)calloc(1, sizeof(st_toggle_cmd));
    if (c) {
      c->is_stream = (strcmp(target, "rec") != 0);
      c->enable = (strlen(enable_str) > 0) ? atoi(enable_str) : -1;
      dispatch_to_main_thread(toggle_stereotool_on_main_thread, c);
      success = true;
    } else {
      success = false;
    }
  } else if (strcmp(cmd, "load_stereotool_preset") == 0) {
    char target[32] = {0};
    char preset[512] = {0};
    mg_http_get_var(&hm->body, "target", target, sizeof(target));
    mg_http_get_var(&hm->body, "preset", preset, sizeof(preset));

    if (strlen(preset) > 0) {
      bool is_stream = (strcmp(target, "rec") != 0);
      char full_path[PATH_MAX] = {0};
      if (preset[0] == '/' || strstr(preset, ":\\") != NULL) {
        snprintf(full_path, sizeof(full_path), "%s", preset);
      } else {
        // Chercher dans: bundle Resources/presets, ./presets, ~/.butt/presets, ~/.butt, /usr/share/butt/presets
        bool found = false;
        const char *exe_dir = get_executable_dir();
        if (exe_dir && exe_dir[0] != '\0') {
          snprintf(full_path, sizeof(full_path), "%s/../Resources/presets/%s",
                   exe_dir, preset);
          if (access(full_path, R_OK) == 0)
            found = true;
          if (!found) {
            snprintf(full_path, sizeof(full_path), "%s/presets/%s", exe_dir,
                     preset);
            if (access(full_path, R_OK) == 0)
              found = true;
          }
        }
        if (!found) {
          snprintf(full_path, sizeof(full_path), "presets/%s", preset);
          if (access(full_path, R_OK) == 0)
            found = true;
        }
        if (!found) {
          const char *home = getenv("HOME");
          if (home) {
            snprintf(full_path, sizeof(full_path), "%s/.butt/presets/%s", home,
                     preset);
            if (access(full_path, R_OK) == 0)
              found = true;
            if (!found) {
              snprintf(full_path, sizeof(full_path), "%s/.butt/%s", home,
                       preset);
              if (access(full_path, R_OK) == 0)
                found = true;
            }
          }
        }
        if (!found) {
          snprintf(full_path, sizeof(full_path), "/usr/share/butt/presets/%s",
                   preset);
          if (access(full_path, R_OK) == 0)
            found = true;
        }
        if (!found) {
          snprintf(full_path, sizeof(full_path), "%s", preset);
        }
      }

      st_preset_cmd *c = (st_preset_cmd *)calloc(1, sizeof(st_preset_cmd));
      if (c) {
        c->is_stream = is_stream;
        c->path = strdup(full_path);
        dispatch_to_main_thread(load_st_preset_on_main_thread, c);
        success = true;
      } else {
        success = false;
      }
    } else {
      success = false;
    }
  } else if (strcmp(cmd, "toggle_aes67") == 0) {
    char enable_str[16] = {0};
    mg_http_get_var(&hm->body, "enable", enable_str, sizeof(enable_str));
    int enable = (strlen(enable_str) > 0) ? atoi(enable_str) : -1;
    dispatch_to_main_thread(toggle_aes67_on_main_thread, (void *)(intptr_t)enable);
    success = true;
  } else if (strcmp(cmd, "set_aes67_config") == 0) {
    char ip_str[64] = {0};
    char port_str[16] = {0};
    mg_http_get_var(&hm->body, "ip", ip_str, sizeof(ip_str));
    mg_http_get_var(&hm->body, "port", port_str, sizeof(port_str));
    int new_port = (port_str[0] != '\0') ? atoi(port_str) : (cfg.aes67.port ? cfg.aes67.port : 5004);
    struct in_addr check_addr;
    if (ip_str[0] != '\0' && inet_pton(AF_INET, ip_str, &check_addr) == 1 &&
        new_port > 0 && new_port <= 65535) {
      aes67_cfg_cmd *ac = (aes67_cfg_cmd *)calloc(1, sizeof(aes67_cfg_cmd));
      if (ac) {
        strncpy(ac->ip, ip_str, sizeof(ac->ip) - 1);
        ac->port = new_port;
        dispatch_to_main_thread(set_aes67_config_on_main_thread, ac);
        success = true;
      } else {
        success = false;
      }
    } else {
      success = false;
    }
  } else if (strcmp(cmd, "toggle_aes67_ptp") == 0) {
    char enable_str[16] = {0};
    mg_http_get_var(&hm->body, "enable", enable_str, sizeof(enable_str));
    int enable = (strlen(enable_str) > 0) ? atoi(enable_str) : -1;
    dispatch_to_main_thread(toggle_aes67_ptp_on_main_thread,
                            (void *)(intptr_t)enable);
    success = true;
  } else if (strcmp(cmd, "set_silence_config") == 0) {
    char thresh_str[32] = {0};
    char delay_str[32] = {0};
    mg_http_get_var(&hm->body, "threshold_db", thresh_str, sizeof(thresh_str));
    mg_http_get_var(&hm->body, "alert_delay_seconds", delay_str,
                    sizeof(delay_str));
    silence_cfg_cmd *sc =
        (silence_cfg_cmd *)calloc(1, sizeof(silence_cfg_cmd));
    if (sc) {
      float t_db = (thresh_str[0] != '\0') ? (float)fabs(atof(thresh_str))
                                           : cfg.audio.silence_level;
      float d_sec = (delay_str[0] != '\0') ? (float)atof(delay_str)
                                           : s_visual_silence_alert_sec;
      sc->threshold_db = t_db;
      sc->alert_delay_sec = d_sec;
      dispatch_to_main_thread(set_silence_config_on_main_thread, sc);
      success = true;
    } else {
      success = false;
    }
  } else if (strcmp(cmd, "toggle_auto_reconnect") == 0) {
    char enable_str[16] = {0};
    mg_http_get_var(&hm->body, "enable", enable_str, sizeof(enable_str));
    int enable = (strlen(enable_str) > 0) ? atoi(enable_str) : -1;
    dispatch_to_main_thread(toggle_auto_reconnect_on_main_thread,
                            (void *)(intptr_t)enable);
    success = true;
  } else {
    success = false;
  }

  mg_http_reply(c, 200, security_headers, "{\"status\": \"%s\"}",
                success ? "ok" : "error");
}

static const char *get_web_dist_dir(void) {
  static char s_resolved_dir[PATH_MAX] = {0};
  if (s_resolved_dir[0] != '\0')
    return s_resolved_dir;

  // 1. Variable d'environnement explicite si fournie
  const char *env_web_dir = getenv("BUTT_WEB_DIR");
  if (env_web_dir && env_web_dir[0] != '\0') {
    struct stat st;
    if (stat(env_web_dir, &st) == 0 && S_ISDIR(st.st_mode)) {
      snprintf(s_resolved_dir, sizeof(s_resolved_dir), "%s", env_web_dir);
      return s_resolved_dir;
    }
  }

  // 2. Chemins relatifs au binaire (Bundle macOS Contents/Resources/web-ui ou dev)
  const char *exe_dir = get_executable_dir();
  if (exe_dir && exe_dir[0] != '\0') {
    const char *rel_candidates[] = {
        "/../Resources/web-ui",
        "/../Resources/web-ui/dist",
        "/../web-ui/dist",
        "/web-ui/dist",
        NULL};
    for (int i = 0; rel_candidates[i] != NULL; i++) {
      char candidate[PATH_MAX];
      snprintf(candidate, sizeof(candidate), "%s%s", exe_dir, rel_candidates[i]);
      struct stat st;
      if (stat(candidate, &st) == 0 && S_ISDIR(st.st_mode)) {
        char real_buf[PATH_MAX];
        if (realpath(candidate, real_buf))
          snprintf(s_resolved_dir, sizeof(s_resolved_dir), "%s", real_buf);
        else
          snprintf(s_resolved_dir, sizeof(s_resolved_dir), "%s", candidate);
        return s_resolved_dir;
      }
    }
  }

  // 3. Chemins relatifs au répertoire courant et installation Linux
  static const char *candidate_dirs[] = {
      "web-ui/dist", "./web-ui/dist", "../web-ui/dist", "/usr/share/butt/web-ui",
      NULL};
  for (int i = 0; candidate_dirs[i] != NULL; i++) {
    struct stat st;
    if (stat(candidate_dirs[i], &st) == 0 && S_ISDIR(st.st_mode)) {
      snprintf(s_resolved_dir, sizeof(s_resolved_dir), "%s", candidate_dirs[i]);
      return s_resolved_dir;
    }
  }

  snprintf(s_resolved_dir, sizeof(s_resolved_dir), "%s", "web-ui/dist");
  return s_resolved_dir;
}

static void ev_handler(struct mg_connection *c, int ev, void *ev_data) {
  if (ev == MG_EV_HTTP_MSG) {
    struct mg_http_message *hm = (struct mg_http_message *)ev_data;
    if (mg_match(hm->uri, mg_str("/api/status"), NULL)) {
      if (check_access(c, hm))
        handle_api_status(c, hm);
    } else if (mg_match(hm->uri, mg_str("/api/control"), NULL)) {
      if (check_access(c, hm))
        handle_api_control(c, hm);
    } else if (mg_match(hm->uri, mg_str("/ws"), NULL)) {
      if (check_access(c, hm))
        mg_ws_upgrade(c, hm, NULL);
    } else {
      // Static files : pas d'auth (HTML/JS/CSS publics)
      struct mg_http_serve_opts opts = {0};
      opts.root_dir = get_web_dist_dir();
      opts.extra_headers = "Cache-Control: no-cache\r\n"
                           "X-Frame-Options: DENY\r\n"
                           "X-Content-Type-Options: nosniff\r\n";
      mg_http_serve_dir(c, hm, &opts);
    }
  }
}

static void *server_worker(void *arg) {
  (void)arg;
  uint64_t last_push = 0;
  while (running) {
    mg_mgr_poll(&mgr, 1); // Fast 1ms polling

    uint64_t now = mg_millis();
    if (now - last_push >= 50) { // 20Hz broadcast
      bool has_ws_client = false;
      for (struct mg_connection *c = mgr.conns; c != NULL; c = c->next) {
        if (c->is_websocket) {
          has_ws_client = true;
          break;
        }
      }
      if (has_ws_client) {
        char *json = get_status_json();
        size_t json_len = strlen(json);
        for (struct mg_connection *c = mgr.conns; c != NULL; c = c->next) {
          if (c->is_websocket) {
            mg_ws_send(c, json, json_len, 1); // 1 = WEBSOCKET_OP_TEXT
          }
        }
        free(json);
      }
      last_push = now;
    }
  }
  return NULL;
}

int web_api_start(int port) {
  if (running)
    return -1;

  if (!init_auth_token())
    return -1;

  int target_port = port;
  const char *env_port = getenv("BUTT_WEB_PORT");
  if (env_port && atoi(env_port) > 0) {
    target_port = atoi(env_port);
  }

  // Bind sur localhost par défaut, 0.0.0.0 si BUTT_WEB_BIND explicite
  const char *bind_addr = "127.0.0.1";
  const char *env_bind = getenv("BUTT_WEB_BIND");
  if (env_bind && strlen(env_bind) > 0) {
    bind_addr = env_bind;
  }

  char addr[64];
  snprintf(addr, sizeof(addr), "http://%s:%d", bind_addr, target_port);

  mg_mgr_init(&mgr);
  nc = mg_http_listen(&mgr, addr, ev_handler, NULL);

  // Fallback ports uniquement si pas de BUTT_WEB_PORT explicite
  if (nc == NULL && !env_port) {
    int fallback_ports[] = {8088, 8090, 8081, 8888, 0};
    for (int i = 0; fallback_ports[i] != 0; i++) {
      target_port = fallback_ports[i];
      snprintf(addr, sizeof(addr), "http://%s:%d", bind_addr, target_port);
      nc = mg_http_listen(&mgr, addr, ev_handler, NULL);
      if (nc != NULL)
        break;
    }
  }

  if (nc == NULL) {
    mg_mgr_free(&mgr);
    return -1;
  }

  running = true;
  if (pthread_create(&server_thread, NULL, server_worker, NULL) != 0) {
    running = false;
    mg_mgr_free(&mgr);
    return -1;
  }

  printf("\n");
  printf("═══════════════════════════════════════════════════════════════\n");
  printf("  BUTT Web API started\n");
  printf("───────────────────────────────────────────────────────────────\n");
  printf("  Address:  %s\n", addr);
  printf("  Web UI:   %s\n", get_web_dist_dir());
  // Le code lui-même n'est jamais écrit dans les journaux
  const char *token_src =
      auth_token_path[0] ? auth_token_path : "BUTT_WEB_TOKEN";
  switch (web_auth_mode()) {
  case WEB_AUTH_NEVER:
    printf("  Auth:     DISABLED (BUTT_WEB_AUTH=0) - open to the network\n");
    break;
  case WEB_AUTH_ALWAYS:
    printf("  Auth:     access code always required (see %s)\n", token_src);
    break;
  default:
    printf("  Auth:     free on this machine, access code from the network\n");
    printf("            (see %s)\n", token_src);
  }
  printf("═══════════════════════════════════════════════════════════════\n");
  printf("\n");

  return 0;
}

void web_api_stop(void) {
  if (!running)
    return;
  running = false;
  pthread_join(server_thread, NULL);
  mg_mgr_free(&mgr);
}

bool web_api_is_running(void) { return running; }
