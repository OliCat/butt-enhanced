#include "web_api.h"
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
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "FLTK/fl_callbacks.h"
#include "FLTK/fl_funcs.h"
#include "FLTK/flgui.h"

// Internal BUTT functions from fl_funcs.cpp
extern void connect_on_main_thread(void *userdata);
extern void disconnect_on_main_thread(void *userdata);
extern void start_record_on_main_thread(void *userdata);
extern void stop_record_on_main_thread(void *userdata);

// Atomic listener count from fl_timer_funcs.cpp
extern atom_int_t g_listener_count;

// Peak and instant dB levels from vu_meter.cpp
extern float left_peak_dB;
extern float right_peak_dB;
extern float left_instant_dB;
extern float right_instant_dB;

static struct mg_mgr mgr;
static struct mg_connection *nc;
static bool running = false;
static pthread_t server_thread;

// Authentication token (32 hex chars + null terminator)
static char auth_token[33] = {0};

static void generate_auth_token(void) {
  FILE *fp = fopen("/dev/urandom", "rb");
  if (fp) {
    unsigned char bytes[16];
    if (fread(bytes, 1, 16, fp) == 16) {
      for (int i = 0; i < 16; i++) {
        sprintf(auth_token + (i * 2), "%02x", bytes[i]);
      }
    }
    fclose(fp);
  }
  if (auth_token[0] == '\0') {
    // Fallback si /dev/urandom échoue
    srand((unsigned)time(NULL) ^ getpid());
    for (int i = 0; i < 16; i++) {
      sprintf(auth_token + (i * 2), "%02x", rand() & 0xff);
    }
  }
}

const char *web_api_get_token(void) { return auth_token; }

// UI synchronization callbacks executed on the main GUI/headless thread
static void switch_audio_device_on_main_thread(void *userdata) {
  int idx = (int)(intptr_t)userdata;
  if (cfg.audio.pcm_list && idx >= 0 && idx < cfg.audio.dev_count &&
      cfg.audio.pcm_list[idx]) {
    cfg.audio.dev_num = idx;
    if (cfg.audio.dev_name)
      free(cfg.audio.dev_name);
    cfg.audio.dev_name = strdup(cfg.audio.pcm_list[idx]->name);
    if (cfg.audio.pcm_list[idx]->num_of_channels > 1 &&
        cfg.audio.left_ch == 1 && cfg.audio.right_ch == 1) {
      cfg.audio.left_ch = 1;
      cfg.audio.right_ch = 2;
    }
    if (!g_headless_mode) {
      update_samplerates_list();
    }
    snd_reopen_streams();
    if (!g_headless_mode && fl_g) {
      if (fl_g->choice_cfg_dev) {
        fl_g->choice_cfg_dev->value(idx);
      }
      update_channel_lists();
    }
  }
}

static void switch_server_on_main_thread(void *userdata) {
  int idx = (int)(intptr_t)userdata;
  if (idx >= 0 && idx < cfg.main.num_of_srv) {
    cfg.selected_srv = idx;
    if (!g_headless_mode && fl_g && fl_g->choice_cfg_act_srv) {
      fl_g->choice_cfg_act_srv->value(idx);
      choice_cfg_act_srv_cb();
    }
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
  if (!g_headless_mode && fl_g && fl_g->check_aes67_enable) {
    fl_g->check_aes67_enable->value(cfg.aes67.active);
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
}

static void load_st_preset_on_main_thread(void *userdata) {
  st_preset_cmd *c = (st_preset_cmd *)userdata;
  if (!c)
    return;

  char **slot = c->is_stream ? &cfg.stereo_tool.preset_file_stream
                             : &cfg.stereo_tool.preset_file_rec;
  stereo_tool_t *st = c->is_stream ? &st_stream : &st_record;

  free(*slot);
  *slot = c->path; // ownership transferred
  if (st->instance)
    stereo_tool_load_preset(st, *slot);

  free(c);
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
}

static void add_preset_if_unique(cJSON *arr, const char *name,
                                 const char *path) {
  int size = cJSON_GetArraySize(arr);
  for (int i = 0; i < size; i++) {
    cJSON *item = cJSON_GetArrayItem(arr, i);
    cJSON *p = cJSON_GetObjectItem(item, "path");
    if (p && p->valuestring && strcmp(p->valuestring, path) == 0) {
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
  // 1. Current working directory presets/
  scan_presets_dir(arr, "./presets");
  scan_presets_dir(arr, "presets");

  // 2. ~/.butt/presets/ and ~/.butt
  const char *home = getenv("HOME");
  if (home) {
    char user_presets[1024];
    snprintf(user_presets, sizeof(user_presets), "%s/.butt/presets", home);
    scan_presets_dir(arr, user_presets);
    snprintf(user_presets, sizeof(user_presets), "%s/.butt", home);
    scan_presets_dir(arr, user_presets);
  }

  // 3. Current active stream/rec presets
  if (cfg.stereo_tool.preset_file_stream &&
      strlen(cfg.stereo_tool.preset_file_stream) > 0) {
    const char *base = strrchr(cfg.stereo_tool.preset_file_stream, '/');
    base = base ? base + 1 : cfg.stereo_tool.preset_file_stream;
    add_preset_if_unique(arr, base, cfg.stereo_tool.preset_file_stream);
  }
  if (cfg.stereo_tool.preset_file_rec &&
      strlen(cfg.stereo_tool.preset_file_rec) > 0) {
    const char *base = strrchr(cfg.stereo_tool.preset_file_rec, '/');
    base = base ? base + 1 : cfg.stereo_tool.preset_file_rec;
    add_preset_if_unique(arr, base, cfg.stereo_tool.preset_file_rec);
  }
}

static char *get_status_json(void) {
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
  cJSON_AddNumberToObject(audio_obj, "selected_index", cfg.audio.dev_num);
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
  cJSON *aes_obj = cJSON_AddObjectToObject(root, "aes67");
  aes67_output_t *aes_inst = aes67_output_get_global_instance();
  bool aes_active = aes_inst && aes67_output_is_active(aes_inst);
  cJSON_AddBoolToObject(aes_obj, "active", aes_active);
  cJSON_AddStringToObject(aes_obj, "destination_ip",
                          (cfg.aes67.ip && strlen(cfg.aes67.ip) > 0)
                              ? cfg.aes67.ip
                              : "239.69.145.58");
  cJSON_AddNumberToObject(aes_obj, "destination_port",
                          cfg.aes67.port ? cfg.aes67.port : 5004);
  cJSON_AddNumberToObject(aes_obj, "sample_rate",
                          cfg.audio.samplerate ? cfg.audio.samplerate : 48000);
  cJSON_AddNumberToObject(aes_obj, "channels", 2);
  cJSON_AddNumberToObject(aes_obj, "bit_depth", 24);
  cJSON_AddBoolToObject(aes_obj, "ptp_enabled", cfg.aes67.ptp != 0);
  cJSON_AddBoolToObject(aes_obj, "sap_enabled", cfg.aes67.sap != 0);
  cJSON_AddNumberToObject(aes_obj, "packets_sent",
                          aes_inst ? (double)aes_inst->packets_sent : 0);
  cJSON_AddNumberToObject(aes_obj, "bytes_sent",
                          aes_inst ? (double)aes_inst->bytes_sent : 0);
  cJSON_AddNumberToObject(aes_obj, "last_interval_us",
                          aes_inst ? aes_inst->last_interval_us : 0);

  char *json_str = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return json_str;
}

static bool check_auth(struct mg_http_message *hm) {
  // Extraire le header Authorization
  struct mg_str *auth_hdr = mg_http_get_header(hm, "Authorization");
  if (auth_hdr == NULL) {
    return false;
  }

  // Format attendu : "Bearer <token>"
  char bearer[256];
  if (auth_hdr->len >= sizeof(bearer)) {
    return false;
  }
  memcpy(bearer, auth_hdr->buf, auth_hdr->len);
  bearer[auth_hdr->len] = '\0';

  char expected[64];
  snprintf(expected, sizeof(expected), "Bearer %s", auth_token);

  return strcmp(bearer, expected) == 0;
}

static const char *security_headers =
    "Content-Type: application/json\r\n"
    "Access-Control-Allow-Origin: http://localhost:5173\r\n"
    "Access-Control-Allow-Methods: GET, POST\r\n"
    "Access-Control-Allow-Headers: Authorization, Content-Type\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "X-Frame-Options: DENY\r\n"
    "Content-Security-Policy: default-src 'self'\r\n";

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
    }
  } else if (strcmp(cmd, "emergency_stop") == 0) {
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
      char full_path[1024];
      if (preset[0] == '/' || strstr(preset, ":\\") != NULL) {
        snprintf(full_path, sizeof(full_path), "%s", preset);
      } else {
        // Check ./presets/preset, then ~/.butt/presets/preset
        snprintf(full_path, sizeof(full_path), "presets/%s", preset);
        if (access(full_path, R_OK) != 0) {
          const char *home = getenv("HOME");
          if (home) {
            snprintf(full_path, sizeof(full_path), "%s/.butt/presets/%s", home,
                     preset);
            if (access(full_path, R_OK) != 0) {
              snprintf(full_path, sizeof(full_path), "%s", preset);
            }
          }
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
  } else {
    success = false;
  }

  mg_http_reply(c, 200, security_headers, "{\"status\": \"%s\"}",
                success ? "ok" : "error");
}

static const char *get_web_dist_dir(void) {
  static const char *candidate_dirs[] = {
      "web-ui/dist", "./web-ui/dist", "../web-ui/dist", "/usr/share/butt/web-ui",
      NULL};
  for (int i = 0; candidate_dirs[i] != NULL; i++) {
    struct stat st;
    if (stat(candidate_dirs[i], &st) == 0 && S_ISDIR(st.st_mode)) {
      return candidate_dirs[i];
    }
  }
  return "web-ui/dist";
}

static void ev_handler(struct mg_connection *c, int ev, void *ev_data) {
  if (ev == MG_EV_HTTP_MSG) {
    struct mg_http_message *hm = (struct mg_http_message *)ev_data;
    if (mg_match(hm->uri, mg_str("/api/status"), NULL)) {
      if (!check_auth(hm)) {
        mg_http_reply(c, 401,
                      "Content-Type: application/json\r\n"
                      "WWW-Authenticate: Bearer realm=\"BUTT Web API\"\r\n",
                      "{\"error\": \"Unauthorized\", \"message\": \"Valid "
                      "Bearer token required\"}");
        return;
      }
      handle_api_status(c, hm);
    } else if (mg_match(hm->uri, mg_str("/api/control"), NULL)) {
      if (!check_auth(hm)) {
        mg_http_reply(c, 401,
                      "Content-Type: application/json\r\n"
                      "WWW-Authenticate: Bearer realm=\"BUTT Web API\"\r\n",
                      "{\"error\": \"Unauthorized\", \"message\": \"Valid "
                      "Bearer token required\"}");
        return;
      }
      handle_api_control(c, hm);
    } else if (mg_match(hm->uri, mg_str("/ws"), NULL)) {
      if (!check_auth(hm)) {
        mg_http_reply(c, 401, "Content-Type: text/plain\r\n",
                      "Unauthorized: WebSocket upgrade requires valid Bearer "
                      "token");
        return;
      }
      mg_ws_upgrade(c, hm, NULL);
    } else {
      // Static files : pas d'auth (HTML/JS/CSS publics)
      struct mg_http_serve_opts opts = {0};
      opts.root_dir = get_web_dist_dir();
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
      char *json = get_status_json();
      for (struct mg_connection *c = mgr.conns; c != NULL; c = c->next) {
        if (c->is_websocket) {
          mg_ws_send(c, json, strlen(json), 1); // 1 = WEBSOCKET_OP_TEXT
        }
      }
      free(json);
      last_push = now;
    }
  }
  return NULL;
}

int web_api_start(int port) {
  if (running)
    return -1;

  // Générer le token au démarrage
  generate_auth_token();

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
  printf("  Token:    %s\n", auth_token);
  printf("───────────────────────────────────────────────────────────────\n");
  printf("  Use this token in Authorization header:\n");
  printf("    Authorization: Bearer %s\n", auth_token);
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
