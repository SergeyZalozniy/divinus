#include "app_config.h"

const char *appconf_paths[] = {"./divinus.yaml", "/etc/divinus.yaml", NULL};

struct AppConfig app_config;

/* Config file that app_config_save() replaced in this run, its previous
 * content being kept as <path>.bak; empty while nothing was saved */
static char app_config_saved[PATH_MAX];

static void app_config_backup(const char *conf_path) {
    /* A later save in the same run keeps the original as the backup */
    if (EQUALS(app_config_saved, conf_path)) return;

    char bak_path[PATH_MAX + 8];
    snprintf(bak_path, sizeof(bak_path), "%s.bak", conf_path);
    remove(bak_path);
    if (!rename(conf_path, bak_path))
        snprintf(app_config_saved, sizeof(app_config_saved), "%s", conf_path);
}

static inline void app_config_open(FILE **file, const char *flags) {
    const char **path = appconf_paths;
    char conf_path[PATH_MAX], exe_path[PATH_MAX];
    *file = NULL;

    ssize_t exe_len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    if (exe_len != -1) {
        char *dir = dirname(exe_path);
        exe_path[exe_len] = '\0';
        snprintf(conf_path, sizeof(conf_path), "%s/divinus.yaml", dir);
        if (!access(conf_path, F_OK)) {
            if (*flags == 'w')
                app_config_backup(conf_path);
            *file = fopen(conf_path, flags);
            return;
        }
    }

    while (*path) {
        if (access(*path++, F_OK)) continue;
        if (*flags == 'w')
            app_config_backup(*(path - 1));
        *file = fopen(*(path - 1), flags);
        break;
    }
}

/* Undoes this run's app_config_save(), if any, by putting the .bak it
 * made back in place. A .bak left by an earlier run or by someone else is
 * never touched, so a config edited while divinus was stopped survives. */
void app_config_restore(void) {
    if (!*app_config_saved) return;

    char bak_path[PATH_MAX + 8];
    snprintf(bak_path, sizeof(bak_path), "%s.bak", app_config_saved);
    if (!access(bak_path, F_OK)) {
        remove(app_config_saved);
        rename(bak_path, app_config_saved);
    }
    *app_config_saved = '\0';
}

int app_config_save(void) {
    FILE *file;

    app_config_open(&file, "w");
    if (!file)
        HAL_ERROR("app_config", "Can't open config file for writing\n");

    fprintf(file, "system:\n");
    fprintf(file, "  sensor_config: %s\n", app_config.sensor_config);
    fprintf(file, "  web_port: %d\n", app_config.web_port);
    if (!EMPTY(*app_config.web_whitelist)) {
        fprintf(file, "  web_whitelist:\n");
        for (int i = 0; app_config.web_whitelist[i] && *app_config.web_whitelist[i]; i++) {
            fprintf(file, "    - %s\n", app_config.web_whitelist[i]);
        }
    }
    fprintf(file, "  web_enable_auth: %s\n", app_config.web_enable_auth ? "true" : "false");
    fprintf(file, "  web_auth_user: %s\n", app_config.web_auth_user);
    fprintf(file, "  web_auth_pass: %s\n", app_config.web_auth_pass);
    fprintf(file, "  web_auth_skiplocal: %s\n", app_config.web_auth_skiplocal ? "true" : "false");
    fprintf(file, "  web_enable_static: %s\n", app_config.web_enable_static ? "true" : "false");
    fprintf(file, "  web_majestic_compat: %s\n", app_config.web_majestic_compat ? "true" : "false");
    fprintf(file, "  isp_thread_stack_size: %d\n", app_config.isp_thread_stack_size);
    fprintf(file, "  venc_stream_thread_stack_size: %d\n", app_config.venc_stream_thread_stack_size);
    fprintf(file, "  web_server_thread_stack_size: %d\n", app_config.web_server_thread_stack_size);
    fprintf(file, "  time_format: %s\n", timefmt);
    fprintf(file, "  watchdog: %d\n", app_config.watchdog);

    fprintf(file, "night_mode:\n");
    fprintf(file, "  enable: %s\n", app_config.night_mode_enable ? "true" : "false");
    fprintf(file, "  ir_sensor_pin: %d\n", app_config.ir_sensor_pin);
    fprintf(file, "  ir_sensor_invert: %s\n", app_config.ir_sensor_invert ? "true" : "false");
    fprintf(file, "  check_interval_s: %d\n", app_config.check_interval_s);
    fprintf(file, "  night_delay_s: %d\n", app_config.night_delay_s);
    fprintf(file, "  day_delay_s: %d\n", app_config.day_delay_s);
    fprintf(file, "  day_min_lum: %d\n", app_config.day_min_lum);
    fprintf(file, "  day_max_gain: %d\n", app_config.day_max_gain);
    fprintf(file, "  ir_cut_pin1: %d\n", app_config.ir_cut_pin1);
    fprintf(file, "  ir_cut_pin2: %d\n", app_config.ir_cut_pin2);
    fprintf(file, "  ir_led_pin: %d\n", app_config.ir_led_pin);
    fprintf(file, "  ir_led_follow: %s\n", app_config.ir_led_follow ? "true" : "false");
    fprintf(file, "  pin_switch_delay_us: %d\n", app_config.pin_switch_delay_us);
    fprintf(file, "  adc_device: %s\n", app_config.adc_device);
    {
        char lamp[16] = "";
        if (app_config.night_lamp & HAL_LIGHT_IR) strcat(lamp, "ir");
        if (app_config.night_lamp & HAL_LIGHT_WHITE) {
            if (lamp[0]) strcat(lamp, ",");
            strcat(lamp, "white");
        }
        if (!lamp[0]) strcpy(lamp, "none");
        fprintf(file, "  lamp: %s\n", lamp);
    }
    fprintf(file, "  adc_threshold: %d\n", app_config.adc_threshold);

    fprintf(file, "isp:\n");
    fprintf(file, "  mirror: %s\n", app_config.mirror ? "true" : "false");
    fprintf(file, "  flip: %s\n", app_config.flip ? "true" : "false");
    fprintf(file, "  low_delay: %s\n", app_config.low_delay ? "true" : "false");
    fprintf(file, "  antiflicker: %d\n", app_config.antiflicker);

    fprintf(file, "mdns:\n");
    fprintf(file, "  enable: %s\n", app_config.mdns_enable ? "true" : "false");

    fprintf(file, "onvif:\n");
    fprintf(file, "  enable: %s\n", app_config.onvif_enable ? "true" : "false");
    fprintf(file, "  enable_auth: %s\n", app_config.onvif_enable_auth ? "true" : "false");
    fprintf(file, "  auth_user: %s\n", app_config.onvif_auth_user);
    fprintf(file, "  auth_pass: %s\n", app_config.onvif_auth_pass);

    fprintf(file, "rtsp:\n");
    fprintf(file, "  enable: %s\n", app_config.rtsp_enable ? "true" : "false");
    fprintf(file, "  port: %d\n", app_config.rtsp_port);
    fprintf(file, "  audio_codec: %s\n", app_config.rtsp_audio_codec);
    fprintf(file, "  enable_auth: %s\n", app_config.rtsp_enable_auth ? "true" : "false");
    fprintf(file, "  auth_user: %s\n", app_config.rtsp_auth_user);
    fprintf(file, "  auth_pass: %s\n", app_config.rtsp_auth_pass);

    fprintf(file, "record:\n");
    fprintf(file, "  enable: %s\n", app_config.record_enable ? "true" : "false");
    fprintf(file, "  continuous: %s\n", app_config.record_continuous ? "true" : "false");
    fprintf(file, "  path: %s\n", app_config.record_path);
    fprintf(file, "  filename: %s\n", app_config.record_filename);
    fprintf(file, "  segment_duration: %d\n", app_config.record_segment_duration);
    fprintf(file, "  segment_size: %d\n", app_config.record_segment_size);

    fprintf(file, "stream:\n");
    fprintf(file, "  enable: %s\n", app_config.stream_enable ? "true" : "false");
    fprintf(file, "  udp_srcport: %d\n", app_config.stream_udp_srcport);
    if (!EMPTY(*app_config.stream_dests)) {
        fprintf(file, "  dest:\n");
        for (int i = 0; app_config.stream_dests[i] && *app_config.stream_dests[i]; i++) {
            fprintf(file, "    - %s\n", app_config.stream_dests[i]);
        }
    }

    fprintf(file, "audio:\n");
    fprintf(file, "  enable: %s\n", app_config.audio_enable ? "true" : "false");
    fprintf(file, "  bitrate: %d\n", app_config.audio_bitrate);
    fprintf(file, "  gain: %d\n", app_config.audio_gain);
    fprintf(file, "  srate: %d\n", app_config.audio_srate);
    fprintf(file, "  speaker_enable: %s\n", app_config.audio_speaker_enable ? "true" : "false");
    fprintf(file, "  speaker_pins: [");
    for (int i = 0; i < app_config.audio_speaker_pin_count; i++)
        fprintf(file, "%s%d", i ? ", " : "", app_config.audio_speaker_pins[i]);
    fprintf(file, "]\n");
    {
        bool mixed = false;
        for (int i = 1; i < app_config.audio_speaker_pin_count; i++)
            if (app_config.audio_speaker_pin_invert[i] != app_config.audio_speaker_pin_invert[0])
                mixed = true;
        if (mixed) {
            fprintf(file, "  speaker_pin_invert: [");
            for (int i = 0; i < app_config.audio_speaker_pin_count; i++)
                fprintf(file, "%s%s", i ? ", " : "",
                    app_config.audio_speaker_pin_invert[i] ? "true" : "false");
            fprintf(file, "]\n");
        } else
            fprintf(file, "  speaker_pin_invert: %s\n",
                app_config.audio_speaker_pin_count && app_config.audio_speaker_pin_invert[0] ?
                "true" : "false");
    }
    fprintf(file, "  speaker_hold_ms: %u\n", app_config.audio_speaker_hold_ms);
    fprintf(file, "  out_volume: %u\n", app_config.audio_out_volume);
    fprintf(file, "  talk_mutes_mic: %s\n", app_config.audio_talk_mutes_mic ? "true" : "false");

    fprintf(file, "mp4:\n");
    fprintf(file, "  enable: %s\n", app_config.mp4_enable ? "true" : "false");
    fprintf(file, "  codec: %s\n", app_config.mp4_codecH265 ? "H.265" : "H.264");
    fprintf(file, "  mode: %d\n", app_config.mp4_mode);
    fprintf(file, "  width: %d\n", app_config.mp4_width);
    fprintf(file, "  height: %d\n", app_config.mp4_height);
    fprintf(file, "  fps: %d\n", app_config.mp4_fps);
    fprintf(file, "  gop: %d\n", app_config.mp4_gop);
    fprintf(file, "  profile: %d\n", app_config.mp4_profile);
    fprintf(file, "  bitrate: %d\n", app_config.mp4_bitrate);
    fprintf(file, "  intra_refresh: %s\n", app_config.mp4_intraRefresh ? "true" : "false");
    fprintf(file, "  intra_refresh_mode: %s\n", app_config.mp4_intraRefreshMode ? "column" : "row");
    fprintf(file, "  intra_refresh_num: %d\n", app_config.mp4_intraRefreshNum);
    fprintf(file, "  intra_refresh_qp: %d\n", app_config.mp4_intraRefreshQp);
    if (app_config.mp4_ipQpDelta == HAL_IPQPDELTA_AUTO)
        fprintf(file, "  ip_qp_delta: auto\n");
    else
        fprintf(file, "  ip_qp_delta: %d\n", app_config.mp4_ipQpDelta);
    fprintf(file, "  roi_enable: %s\n", app_config.mp4_roiEnable ? "true" : "false");
    fprintf(file, "  roi_x: %d\n", app_config.mp4_roiX);
    fprintf(file, "  roi_y: %d\n", app_config.mp4_roiY);
    fprintf(file, "  roi_w: %d\n", app_config.mp4_roiW);
    fprintf(file, "  roi_h: %d\n", app_config.mp4_roiH);
    fprintf(file, "  roi_qp_delta: %d\n", app_config.mp4_roiQpDelta);

    fprintf(file, "sub:\n");
    fprintf(file, "  enable: %s\n", app_config.sub_enable ? "true" : "false");
    fprintf(file, "  codec: %s\n", app_config.sub_codecH265 ? "H.265" : "H.264");
    fprintf(file, "  mode: %d\n", app_config.sub_mode);
    fprintf(file, "  width: %d\n", app_config.sub_width);
    fprintf(file, "  height: %d\n", app_config.sub_height);
    fprintf(file, "  fps: %d\n", app_config.sub_fps);
    fprintf(file, "  gop: %d\n", app_config.sub_gop);
    fprintf(file, "  profile: %d\n", app_config.sub_profile);
    fprintf(file, "  bitrate: %d\n", app_config.sub_bitrate);
    fprintf(file, "  intra_refresh: %s\n", app_config.sub_intraRefresh ? "true" : "false");
    fprintf(file, "  intra_refresh_mode: %s\n", app_config.sub_intraRefreshMode ? "column" : "row");
    fprintf(file, "  intra_refresh_num: %d\n", app_config.sub_intraRefreshNum);
    fprintf(file, "  intra_refresh_qp: %d\n", app_config.sub_intraRefreshQp);
    if (app_config.sub_ipQpDelta == HAL_IPQPDELTA_AUTO)
        fprintf(file, "  ip_qp_delta: auto\n");
    else
        fprintf(file, "  ip_qp_delta: %d\n", app_config.sub_ipQpDelta);
    fprintf(file, "  roi_enable: %s\n", app_config.sub_roiEnable ? "true" : "false");
    fprintf(file, "  roi_x: %d\n", app_config.sub_roiX);
    fprintf(file, "  roi_y: %d\n", app_config.sub_roiY);
    fprintf(file, "  roi_w: %d\n", app_config.sub_roiW);
    fprintf(file, "  roi_h: %d\n", app_config.sub_roiH);
    fprintf(file, "  roi_qp_delta: %d\n", app_config.sub_roiQpDelta);

    fprintf(file, "osd:\n");
    fprintf(file, "  enable: %s\n", app_config.osd_enable ? "true" : "false");
    for (char i = 0; i < MAX_OSD; i++) {
        char imgEmpty = EMPTY(osds[i].img);
        char textEmpty = EMPTY(osds[i].text);
        if (imgEmpty && textEmpty) continue;

        if (!imgEmpty)
            fprintf(file, "    reg%d_img: %s\n", i, osds[i].img);
        if (!textEmpty)
            fprintf(file, "    reg%d_text: %s\n", i, osds[i].text);
        fprintf(file, "    reg%d_font: %s\n", i, osds[i].font);
        fprintf(file, "    reg%d_opal: %d\n", i, osds[i].opal);
        fprintf(file, "    reg%d_posx: %d\n", i, osds[i].posx);
        fprintf(file, "    reg%d_posy: %d\n", i, osds[i].posy);
        fprintf(file, "    reg%d_size: %.1f\n", i, osds[i].size);
        fprintf(file, "    reg%d_color: %#04x\n", i, osds[i].color);
        fprintf(file, "    reg%d_outl: %#04x\n", i, osds[i].outl);
        fprintf(file, "    reg%d_thick: %.1f\n", i, osds[i].thick);
    }

    fprintf(file, "jpeg:\n");
    fprintf(file, "  enable: %s\n", app_config.jpeg_enable ? "true" : "false");
    fprintf(file, "  width: %d\n", app_config.jpeg_width);
    fprintf(file, "  height: %d\n", app_config.jpeg_height);
    fprintf(file, "  qfactor: %d\n", app_config.jpeg_qfactor);

    fprintf(file, "mjpeg:\n");
    fprintf(file, "  enable: %s\n", app_config.mjpeg_enable ? "true" : "false");
    fprintf(file, "  mode: %d\n", app_config.mjpeg_mode);
    fprintf(file, "  width: %d\n", app_config.mjpeg_width);
    fprintf(file, "  height: %d\n", app_config.mjpeg_height);
    fprintf(file, "  fps: %d\n", app_config.mjpeg_fps);
    fprintf(file, "  bitrate: %d\n", app_config.mjpeg_bitrate);
    fprintf(file, "  qfactor: %d\n", app_config.mjpeg_qfactor);

    fprintf(file, "http_post:\n");
    fprintf(file, "  enable: %s\n", app_config.http_post_enable ? "true" : "false");
    fprintf(file, "  host: %s\n", app_config.http_post_host);
    fprintf(file, "  url: %s\n", app_config.http_post_url);
    fprintf(file, "  login: %s\n", app_config.http_post_login);
    fprintf(file, "  password: %s\n", app_config.http_post_password);
    fprintf(file, "  width: %d\n", app_config.http_post_width);
    fprintf(file, "  height: %d\n", app_config.http_post_height);
    fprintf(file, "  interval: %d\n", app_config.http_post_interval);
    fprintf(file, "  qfactor: %d\n", app_config.http_post_qfactor);

    fclose(file);
    return EXIT_SUCCESS;
}

/* "auto" (the default) or a fixed QP delta between I and P frames */
static void parse_ipqpdelta(struct IniConfig *ini, const char *section, int *value) {
    char str[16] = {0};
    if (parse_param_value_n(ini, section, "ip_qp_delta", str, sizeof(str)) != CONFIG_OK)
        return;
    if (EQUALS_CASE(str, "auto")) {
        *value = HAL_IPQPDELTA_AUTO;
        return;
    }
    int val;
    if (parse_int(ini, section, "ip_qp_delta", -10, 30, &val) == CONFIG_OK)
        *value = val;
}

/* Values of an inline list "[a, b]" / "a, b" / "a", or of a block list
   ("- a" lines); returns the count */
static int parse_values(struct IniConfig *ini, const char *section,
    const char *key, char out[][16], int max) {
    char value[256];
    int count = 0;

    if (parse_param_value_n(ini, section, key, value, sizeof(value)) == CONFIG_OK &&
        value[strspn(value, " \t")]) {
        /* Inline; "[]" is an explicitly empty list */
        char *state = NULL;
        for (char *tok = strtok_r(value, "[], \t", &state); tok && count < max;
            tok = strtok_r(NULL, "[], \t", &state))
            snprintf(out[count++], 16, "%s", tok);
        return count;
    }

    /* parse_list() complains about a missing key, most configs have none */
    if (!strstr(ini->str, key))
        return 0;

    char entries[4][256];
    unsigned int n = 0;
    if (parse_list(ini, section, key, sizeof(entries) / sizeof(*entries), &n, entries) != CONFIG_OK)
        return 0;
    for (unsigned int i = 0; i < n && count < max; i++)
        snprintf(out[count++], 16, "%.15s", entries[i]);
    return count;
}

static int parse_bool_text(const char *text, bool *value) {
    if (!strcasecmp(text, "true") || !strcasecmp(text, "yes") ||
        !strcasecmp(text, "y") || !strcmp(text, "1")) *value = true;
    else if (!strcasecmp(text, "false") || !strcasecmp(text, "no") ||
        !strcasecmp(text, "n") || !strcmp(text, "0")) *value = false;
    else return -1;
    return 0;
}

/* audio: speaker_* keys, read whether the microphone is on or not */
static void parse_speaker(struct IniConfig *ini) {
    const int max = sizeof(app_config.audio_speaker_pins) / sizeof(*app_config.audio_speaker_pins);
    char values[4][16];
    int val, n;

    parse_bool(ini, "audio", "speaker_enable", &app_config.audio_speaker_enable);

    n = parse_values(ini, "audio", "speaker_pins", values, max);
    app_config.audio_speaker_pin_count = 0;
    for (int i = 0; i < n; i++) {
        char *end = NULL;
        long pin = strtol(values[i], &end, 10);
        if (!*values[i] || *end || pin < 0 || pin > 511) {
            HAL_WARNING("config", "Ignoring speaker pin '%s'\n", values[i]);
            continue;
        }
        app_config.audio_speaker_pins[app_config.audio_speaker_pin_count++] = (int)pin;
    }

    /* One value for every pin, or one per pin */
    n = parse_values(ini, "audio", "speaker_pin_invert", values, max);
    if (n == 1) {
        bool inv = false;
        if (!parse_bool_text(values[0], &inv))
            for (int i = 0; i < max; i++) app_config.audio_speaker_pin_invert[i] = inv;
    } else
        for (int i = 0; i < n; i++)
            parse_bool_text(values[i], &app_config.audio_speaker_pin_invert[i]);

    if (parse_int(ini, "audio", "speaker_hold_ms", 0, 600000, &val) == CONFIG_OK)
        app_config.audio_speaker_hold_ms = val;
    if (parse_int(ini, "audio", "out_volume", 0, 100, &val) == CONFIG_OK)
        app_config.audio_out_volume = val;
    parse_bool(ini, "audio", "talk_mutes_mic", &app_config.audio_talk_mutes_mic);
}

/* Encoder ROI: rectangle in percent of the encoded picture, relative QP */
static void parse_roi(struct IniConfig *ini, const char *section, bool *enable,
    unsigned int *x, unsigned int *y, unsigned int *w, unsigned int *h, int *qpDelta) {
    int val;
    parse_bool(ini, section, "roi_enable", enable);
    if (parse_int(ini, section, "roi_x", 0, 99, &val) == CONFIG_OK) *x = val;
    if (parse_int(ini, section, "roi_y", 0, 99, &val) == CONFIG_OK) *y = val;
    if (parse_int(ini, section, "roi_w", 1, 100, &val) == CONFIG_OK) *w = val;
    if (parse_int(ini, section, "roi_h", 1, 100, &val) == CONFIG_OK) *h = val;
    if (parse_int(ini, section, "roi_qp_delta", -10, 10, &val) == CONFIG_OK) *qpDelta = val;
}

enum ConfigError app_config_parse(void) {
    memset(&app_config, 0, sizeof(struct AppConfig));

    app_config.web_port = 8080;
    *app_config.web_whitelist[0] = '\0';
    app_config.web_enable_auth = false;
    app_config.web_auth_skiplocal = false;
    app_config.web_enable_static = false;
    app_config.web_majestic_compat = false;
    app_config.isp_thread_stack_size = 16 * 1024;
    app_config.venc_stream_thread_stack_size = 16 * 1024;
    app_config.web_server_thread_stack_size = 32 * 1024;
    app_config.watchdog = 0;

    app_config.mdns_enable = false;

    app_config.osd_enable = false;

    app_config.onvif_enable = false;
    app_config.onvif_enable_auth = false;
    app_config.onvif_auth_user[0] = '\0';
    app_config.onvif_auth_pass[0] = '\0';

    app_config.rtsp_enable = false;
    app_config.rtsp_port = 554;
    strcpy(app_config.rtsp_audio_codec, "mp3");   /* upstream default; the Fullhan image ships pcma in its yaml */
    app_config.rtsp_enable_auth = false;
    app_config.rtsp_auth_user[0] = '\0';
    app_config.rtsp_auth_pass[0] = '\0';

    app_config.record_enable = false;
    app_config.record_continuous = false;
    app_config.record_filename[0] = '\0';
    strcpy(app_config.record_path, "/mnt/sdcard/recordings");
    app_config.record_segment_duration = 0;
    app_config.record_segment_size = 0;

    app_config.stream_enable = false;
    app_config.stream_udp_srcport = 0;
    *app_config.stream_dests[0] = '\0';

    app_config.sensor_config[0] = 0;
    app_config.audio_enable = false;
    app_config.audio_bitrate = 128;
    app_config.audio_gain = 0;
    app_config.audio_speaker_enable = false;
    app_config.audio_speaker_pin_count = 0;
    memset(app_config.audio_speaker_pin_invert, 0, sizeof(app_config.audio_speaker_pin_invert));
    app_config.audio_speaker_hold_ms = 2000;
    app_config.audio_out_volume = 50;
    app_config.audio_talk_mutes_mic = false;
    app_config.jpeg_enable = false;
    app_config.mp4_enable = false;
    app_config.mp4_intraRefresh = false;
    app_config.mp4_intraRefreshMode = HAL_IREFMODE_ROW;
    app_config.mp4_intraRefreshNum = 1;
    app_config.mp4_intraRefreshQp = 0;
    app_config.mp4_ipQpDelta = HAL_IPQPDELTA_AUTO;
    app_config.mp4_roiEnable = false;
    app_config.mp4_roiX = 25;
    app_config.mp4_roiY = 25;
    app_config.mp4_roiW = 50;
    app_config.mp4_roiH = 50;
    app_config.mp4_roiQpDelta = -4;

    app_config.sub_enable = false;
    app_config.sub_codecH265 = false;
    app_config.sub_mode = HAL_VIDMODE_CBR;
    app_config.sub_width = 640;
    app_config.sub_height = 360;
    app_config.sub_fps = 15;
    app_config.sub_gop = 15;
    app_config.sub_profile = HAL_VIDPROFILE_MAIN;
    app_config.sub_bitrate = 512;
    app_config.sub_intraRefresh = false;
    app_config.sub_intraRefreshMode = HAL_IREFMODE_ROW;
    app_config.sub_intraRefreshNum = 1;
    app_config.sub_intraRefreshQp = 0;
    app_config.sub_ipQpDelta = HAL_IPQPDELTA_AUTO;
    app_config.sub_roiEnable = false;
    app_config.sub_roiX = 25;
    app_config.sub_roiY = 25;
    app_config.sub_roiW = 50;
    app_config.sub_roiH = 50;
    app_config.sub_roiQpDelta = -4;

    app_config.mjpeg_enable = false;
    app_config.mjpeg_fps = 15;
    app_config.mjpeg_width = 640;
    app_config.mjpeg_height = 360;
    app_config.mjpeg_bitrate = 1024;
    app_config.mjpeg_qfactor = 50;

    app_config.mirror = false;
    app_config.flip = false;
    app_config.low_delay = false;
    app_config.antiflicker = 0;

    app_config.night_mode_enable = false;
    app_config.ir_sensor_pin = 999;
    app_config.ir_cut_pin1 = 999;
    app_config.ir_cut_pin2 = 999;
    app_config.ir_led_pin = 999;
    app_config.ir_led_follow = true;
    app_config.pin_switch_delay_us = 250;
    app_config.check_interval_s = 10;
    app_config.ir_sensor_invert = false;
    app_config.night_delay_s = 0;
    app_config.day_delay_s = 0;
    app_config.day_min_lum = 0;
    app_config.day_max_gain = 0;
    app_config.adc_device[0] = 0;
    app_config.night_lamp = HAL_LIGHT_IR;
    app_config.adc_threshold = 128;

    struct IniConfig ini;
    memset(&ini, 0, sizeof(struct IniConfig));

    FILE *file;
    app_config_open(&file, "r");
    if (!open_config(&ini, &file))  {
        printf("Can't find config divinus.yaml in:\n"
            "    ./divinus.yaml\n    /etc/divinus.yaml\n");
        return -1;
    }

    enum ConfigError err;
    find_sections(&ini);

    if (plat != HAL_PLATFORM_GM && plat != HAL_PLATFORM_RK) {
        err = parse_param_value(&ini, "system", "sensor_config", app_config.sensor_config);
        if (err != CONFIG_OK && (plat == HAL_PLATFORM_AK ||
             plat == HAL_PLATFORM_V1 || plat == HAL_PLATFORM_V2 ||
             plat == HAL_PLATFORM_V3 || plat == HAL_PLATFORM_V4))
            goto RET_ERR;
    }
    int port, count;
    err = parse_int(&ini, "system", "web_port", 0, USHRT_MAX, &port);
    if (err != CONFIG_OK)
        goto RET_ERR;
    app_config.web_port = (unsigned short)port;
    parse_list(&ini, "system", "web_whitelist",
        sizeof(app_config.web_whitelist) / sizeof(*app_config.web_whitelist),
        &count, app_config.web_whitelist);
    *app_config.web_whitelist[count] = '\0';
    parse_bool(&ini, "system", "web_enable_auth", &app_config.web_enable_auth);
    parse_param_value(
        &ini, "system", "web_auth_user", app_config.web_auth_user);
    parse_param_value(
        &ini, "system", "web_auth_pass", app_config.web_auth_pass);
    parse_bool(&ini, "system", "web_auth_skiplocal", &app_config.web_auth_skiplocal);
    parse_bool(&ini, "system", "web_majestic_compat", &app_config.web_majestic_compat);
    err = parse_bool(
        &ini, "system", "web_enable_static", &app_config.web_enable_static);
    if (err != CONFIG_OK)
        goto RET_ERR;
    err = parse_int(
        &ini, "system", "isp_thread_stack_size", 16 * 1024, INT_MAX,
        &app_config.isp_thread_stack_size);
    if (err != CONFIG_OK)
        goto RET_ERR;
    err = parse_int(
        &ini, "system", "venc_stream_thread_stack_size", 16 * 1024, INT_MAX,
        &app_config.venc_stream_thread_stack_size);
    if (err != CONFIG_OK)
        goto RET_ERR;
    err = parse_int(
        &ini, "system", "web_server_thread_stack_size", 16 * 1024, INT_MAX,
        &app_config.web_server_thread_stack_size);
    if (err != CONFIG_OK)
        goto RET_ERR;
    parse_param_value(&ini, "system", "time_format", timefmt);
    if (EMPTY(timefmt))
        strncpy(timefmt, DEF_TIMEFMT, sizeof(timefmt) - 1);
    parse_int(&ini, "system", "watchdog", 0, INT_MAX, &app_config.watchdog);

    err =
        parse_bool(&ini, "night_mode", "enable", &app_config.night_mode_enable);
    #define PIN_MAX 95
    if (app_config.night_mode_enable) {
        {
            int pin;
            if (parse_int(&ini, "night_mode", "ir_sensor_pin", 0, 999, &pin) == CONFIG_OK &&
                (pin <= PIN_MAX || pin == 999))
                app_config.ir_sensor_pin = pin;
        }
        parse_bool(&ini, "night_mode", "ir_sensor_invert",
            &app_config.ir_sensor_invert);
        parse_int(
            &ini, "night_mode", "check_interval_s", 0, 600,
            &app_config.check_interval_s);
        parse_int(
            &ini, "night_mode", "night_delay_s", 0, 3600,
            (int *)&app_config.night_delay_s);
        parse_int(
            &ini, "night_mode", "day_delay_s", 0, 3600,
            (int *)&app_config.day_delay_s);
        parse_int(
            &ini, "night_mode", "day_min_lum", 0, 255,
            (int *)&app_config.day_min_lum);
        parse_int(
            &ini, "night_mode", "day_max_gain", 0, INT_MAX,
            (int *)&app_config.day_max_gain);
        parse_int(
            &ini, "night_mode", "ir_cut_pin1", 0, PIN_MAX,
            &app_config.ir_cut_pin1);
        parse_int(
            &ini, "night_mode", "ir_cut_pin2", 0, PIN_MAX,
            &app_config.ir_cut_pin2);
        parse_int(
            &ini, "night_mode", "ir_led_pin", 0, PIN_MAX,
            &app_config.ir_led_pin);
        parse_bool(&ini, "night_mode", "ir_led_follow",
            &app_config.ir_led_follow);
        parse_int(
            &ini, "night_mode", "pin_switch_delay_us", 0, 1000,
            &app_config.pin_switch_delay_us);
        parse_param_value(
            &ini, "night_mode", "adc_device", app_config.adc_device);
        {
            char lamp[128] = {0};
            if (parse_param_value_n(&ini, "night_mode", "lamp", lamp, sizeof(lamp)) == CONFIG_OK) {
                int flags = 0, sawNone = 0, valid = 1;
                for (char *p = lamp; *p; ) {
                    p += strspn(p, ",| ");
                    if (!*p) break;
                    size_t len = strcspn(p, ",| ");
                    if (len == 2 && !strncmp(p, "ir", 2))
                        flags |= HAL_LIGHT_IR;
                    else if (len == 5 && !strncmp(p, "white", 5))
                        flags |= HAL_LIGHT_WHITE;
                    else if (len == 4 && !strncmp(p, "none", 4))
                        sawNone = 1;
                    else { valid = 0; break; }
                    p += len;
                }
                if (valid && (flags || sawNone) && !(sawNone && flags))
                    app_config.night_lamp = (hal_light)flags;
            }
        }
        parse_int(
            &ini, "night_mode", "adc_threshold", INT_MIN, INT_MAX,
            &app_config.adc_threshold);
    }

    err = parse_bool(&ini, "isp", "mirror", &app_config.mirror);
    if (err != CONFIG_OK)
        goto RET_ERR;
    err = parse_bool(&ini, "isp", "flip", &app_config.flip);
    if (err != CONFIG_OK)
        goto RET_ERR;
    parse_bool(&ini, "isp", "low_delay", &app_config.low_delay);
    parse_int(&ini, "isp", "antiflicker", -1, 60, &app_config.antiflicker);

    parse_bool(&ini, "mdns", "enable", &app_config.mdns_enable);

    parse_bool(&ini, "osd", "enable", &app_config.osd_enable);
    if (app_config.osd_enable) {
        for (char i = 0; i < MAX_OSD; i++) {
            char param[16];
            int val;
            region_defaults(&osds[i], i);
            sprintf(param, "reg%d_img", i);
            parse_param_value(&ini, "osd", param, osds[i].img);
            sprintf(param, "reg%d_text", i);
            parse_param_value(&ini, "osd", param, osds[i].text);
            sprintf(param, "reg%d_font", i);
            parse_param_value(&ini, "osd", param, osds[i].font);
            sprintf(param, "reg%d_opal", i);
            err = parse_int(&ini, "osd", param, 0, UCHAR_MAX, &val);
            if (err == CONFIG_OK) osds[i].opal = (unsigned char)val;
            sprintf(param, "reg%d_posx", i);
            err = parse_int(&ini, "osd", param, 0, SHRT_MAX, &val);
            if (err == CONFIG_OK) osds[i].posx = (short)val;
            sprintf(param, "reg%d_posy", i);
            err = parse_int(&ini, "osd", param, 0, SHRT_MAX, &val);
            if (err == CONFIG_OK) osds[i].posy = (short)val;
            sprintf(param, "reg%d_size", i);
            parse_double(&ini, "osd", param, 0, INT_MAX, &osds[i].size);
            sprintf(param, "reg%d_color", i);
            parse_int(&ini, "osd", param, 0, USHRT_MAX, &osds[i].color);
            sprintf(param, "reg%d_outl", i);
            parse_int(&ini, "osd", param, 0, USHRT_MAX, &osds[i].outl);
            sprintf(param, "reg%d_thick", i);
            parse_double(&ini, "osd", param, 0, UCHAR_MAX, &osds[i].thick);
            osds[i].updt = 1;
        }
    }

    parse_bool(&ini, "onvif", "enable", &app_config.onvif_enable);
    if (app_config.onvif_enable) {
        parse_bool(&ini, "onvif", "enable_auth", &app_config.onvif_enable_auth);
        parse_param_value(
            &ini, "onvif", "auth_user", app_config.onvif_auth_user);
        parse_param_value(
            &ini, "onvif", "auth_pass", app_config.onvif_auth_pass);
    }

    parse_bool(&ini, "record", "enable", &app_config.record_enable);
    parse_bool(&ini, "record", "continuous", &app_config.record_continuous);
    parse_param_value(
        &ini, "record", "path", app_config.record_path);
    parse_param_value(
        &ini, "record", "filename", app_config.record_filename);
    parse_int(&ini, "record", "segment_duration", 0, INT_MAX,
        &app_config.record_segment_duration);
    parse_int(&ini, "record", "segment_size", 0, INT_MAX,
        &app_config.record_segment_size);

    parse_bool(&ini, "rtsp", "enable", &app_config.rtsp_enable);
    parse_int(&ini, "rtsp", "port", 0, USHRT_MAX, &app_config.rtsp_port);
    {
        /* Bounded, and only the codecs the RTP path implements: anything
         * else would advertise a payload type nothing produces. */
        char codec[16] = {0};
        if (parse_param_value_n(&ini, "rtsp", "audio_codec", codec, sizeof(codec)) == CONFIG_OK) {
            if (EQUALS(codec, "pcma") || EQUALS(codec, "pcmu") || EQUALS(codec, "mp3")) {
                strncpy(app_config.rtsp_audio_codec, codec,
                    sizeof(app_config.rtsp_audio_codec) - 1);
                app_config.rtsp_audio_codec[sizeof(app_config.rtsp_audio_codec) - 1] = 0;
            }
        }
    }
    if (app_config.rtsp_enable) {
        parse_bool(&ini, "rtsp", "enable_auth", &app_config.rtsp_enable_auth);
        parse_param_value(
            &ini, "rtsp", "auth_user", app_config.rtsp_auth_user);
        parse_param_value(
            &ini, "rtsp", "auth_pass", app_config.rtsp_auth_pass);
    }

    parse_bool(&ini, "stream", "enable", &app_config.stream_enable);
    if (app_config.stream_enable) {
        int count, val;
        err = parse_int(&ini, "stream", "udp_srcport", 0, USHRT_MAX, &val);
        if (err == CONFIG_OK) app_config.stream_udp_srcport = (unsigned short)val;
        parse_list(&ini, "stream", "dest",
            sizeof(app_config.stream_dests) / sizeof(*app_config.stream_dests),
            &count, app_config.stream_dests);
        *app_config.stream_dests[count] = '\0';
    }

    parse_bool(&ini, "audio", "enable", &app_config.audio_enable);
    if (app_config.audio_enable) {
        parse_int(&ini, "audio", "bitrate", 32, 320, &app_config.audio_bitrate);
        parse_int(&ini, "audio", "gain", -60, 30, &app_config.audio_gain);
        parse_int(&ini, "audio", "srate", 8000, 96000,
            &app_config.audio_srate);
    }
    parse_speaker(&ini);

    parse_bool(&ini, "mp4", "enable", &app_config.mp4_enable);
    if (app_config.mp4_enable) {
        {
            const char *possible_values[] = {"H.264", "H.265", "H264", "H265", "AVC", "HEVC"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = 0;
            parse_enum(&ini, "mp4", "codec", (void *)&val,
                possible_values, count, 0);
            if (val % 2)
                app_config.mp4_codecH265 = true;
            else
                app_config.mp4_codecH265 = false;
        }
        {
            const char *possible_values[] = {"CBR", "VBR", "QP", "ABR", "AVBR"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = 0;
            parse_enum(&ini, "mp4", "mode", (void *)&val,
                possible_values, count, 0);
            app_config.mp4_mode = val;
        }
        err = parse_int(
            &ini, "mp4", "width", 160, INT_MAX, &app_config.mp4_width);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "mp4", "height", 120, INT_MAX, &app_config.mp4_height);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(&ini, "mp4", "fps", 1, INT_MAX, &app_config.mp4_fps);
        if (err != CONFIG_OK)
            goto RET_ERR;
        app_config.mp4_gop = app_config.mp4_fps;
        parse_int(&ini, "mp4", "gop", 1, USHRT_MAX, &app_config.mp4_gop);
        {
            const char *possible_values[] = {"BP", "MP", "HP"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            const char *possible_values2[] = {"BASELINE", "MAIN", "HIGH"};
            const int count2 = sizeof(possible_values2) / sizeof(const char *);
            int val = 0;
            if (parse_enum(&ini, "mp4", "profile", (void *)&val,
                    possible_values, count, 0) != CONFIG_OK)
                parse_enum( &ini, "mp4", "profile", (void *)&val,
                    possible_values2, count2, 0);
            app_config.mp4_profile = val;
        }
        parse_int(&ini, "mp4", "profile", 0, 2, &app_config.mp4_profile);

        err = parse_int(
            &ini, "mp4", "bitrate", 32, INT_MAX, &app_config.mp4_bitrate);
        if (err != CONFIG_OK)
            goto RET_ERR;

        parse_bool(&ini, "mp4", "intra_refresh", &app_config.mp4_intraRefresh);
        {
            const char *possible_values[] = {"ROW", "COLUMN"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = HAL_IREFMODE_ROW;
            parse_enum(&ini, "mp4", "intra_refresh_mode", (void *)&val,
                possible_values, count, 0);
            app_config.mp4_intraRefreshMode = val;
        }
        parse_int(&ini, "mp4", "intra_refresh_num", 1, INT_MAX,
            &app_config.mp4_intraRefreshNum);
        parse_int(&ini, "mp4", "intra_refresh_qp", 0, 51,
            &app_config.mp4_intraRefreshQp);
        parse_ipqpdelta(&ini, "mp4", &app_config.mp4_ipQpDelta);
        parse_roi(&ini, "mp4", &app_config.mp4_roiEnable, &app_config.mp4_roiX,
            &app_config.mp4_roiY, &app_config.mp4_roiW, &app_config.mp4_roiH,
            &app_config.mp4_roiQpDelta);
    }

    parse_bool(&ini, "sub", "enable", &app_config.sub_enable);
    if (app_config.sub_enable) {
        {
            const char *possible_values[] = {"H.264", "H.265", "H264", "H265", "AVC", "HEVC"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = 0;
            parse_enum(&ini, "sub", "codec", (void *)&val,
                possible_values, count, 0);
            app_config.sub_codecH265 = val % 2;
        }
        {
            const char *possible_values[] = {"CBR", "VBR", "QP", "ABR", "AVBR"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = 0;
            parse_enum(&ini, "sub", "mode", (void *)&val,
                possible_values, count, 0);
            app_config.sub_mode = val;
        }
        err = parse_int(
            &ini, "sub", "width", 160, INT_MAX, (int *)&app_config.sub_width);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "sub", "height", 120, INT_MAX, (int *)&app_config.sub_height);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(&ini, "sub", "fps", 1, INT_MAX, (int *)&app_config.sub_fps);
        if (err != CONFIG_OK)
            goto RET_ERR;
        app_config.sub_gop = app_config.sub_fps;
        parse_int(&ini, "sub", "gop", 1, USHRT_MAX, (int *)&app_config.sub_gop);
        {
            const char *possible_values[] = {"BP", "MP", "HP"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            const char *possible_values2[] = {"BASELINE", "MAIN", "HIGH"};
            const int count2 = sizeof(possible_values2) / sizeof(const char *);
            int val = HAL_VIDPROFILE_MAIN;
            if (parse_enum(&ini, "sub", "profile", (void *)&val,
                    possible_values, count, 0) != CONFIG_OK)
                parse_enum(&ini, "sub", "profile", (void *)&val,
                    possible_values2, count2, 0);
            app_config.sub_profile = val;
        }
        parse_int(&ini, "sub", "profile", 0, 2, (int *)&app_config.sub_profile);
        err = parse_int(
            &ini, "sub", "bitrate", 32, INT_MAX, (int *)&app_config.sub_bitrate);
        if (err != CONFIG_OK)
            goto RET_ERR;

        parse_bool(&ini, "sub", "intra_refresh", &app_config.sub_intraRefresh);
        {
            const char *possible_values[] = {"ROW", "COLUMN"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = HAL_IREFMODE_ROW;
            parse_enum(&ini, "sub", "intra_refresh_mode", (void *)&val,
                possible_values, count, 0);
            app_config.sub_intraRefreshMode = val;
        }
        parse_int(&ini, "sub", "intra_refresh_num", 1, INT_MAX,
            (int *)&app_config.sub_intraRefreshNum);
        parse_int(&ini, "sub", "intra_refresh_qp", 0, 51,
            (int *)&app_config.sub_intraRefreshQp);
        parse_ipqpdelta(&ini, "sub", &app_config.sub_ipQpDelta);
        parse_roi(&ini, "sub", &app_config.sub_roiEnable, &app_config.sub_roiX,
            &app_config.sub_roiY, &app_config.sub_roiW, &app_config.sub_roiH,
            &app_config.sub_roiQpDelta);
    }

    err = parse_bool(&ini, "jpeg", "enable", &app_config.jpeg_enable);
    if (err != CONFIG_OK)
        goto RET_ERR;
    if (app_config.jpeg_enable) {
        err = parse_int(
            &ini, "jpeg", "width", 160, INT_MAX, &app_config.jpeg_width);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "jpeg", "height", 120, INT_MAX, &app_config.jpeg_height);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err =
            parse_int(&ini, "jpeg", "qfactor", 1, 99, &app_config.jpeg_qfactor);
        if (err != CONFIG_OK)
            goto RET_ERR;
    }

    err = parse_bool(&ini, "mjpeg", "enable", &app_config.mjpeg_enable);
    if (err != CONFIG_OK)
        goto RET_ERR;
    if (app_config.mjpeg_enable) {
        {
            const char *possible_values[] = {"CBR", "VBR", "QP"};
            const int count = sizeof(possible_values) / sizeof(const char *);
            int val = 0;
            parse_enum(&ini, "mjpeg", "mode", (void *)&val,
                possible_values, count, 0);
            app_config.mjpeg_mode = val;
        }
        err = parse_int(
            &ini, "mjpeg", "width", 160, INT_MAX, &app_config.mjpeg_width);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "mjpeg", "height", 120, INT_MAX, &app_config.mjpeg_height);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err =
            parse_int(&ini, "mjpeg", "fps", 1, INT_MAX, &app_config.mjpeg_fps);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "mjpeg", "bitrate", 32, INT_MAX, &app_config.mjpeg_bitrate);
        if (err != CONFIG_OK)
            goto RET_ERR;
        parse_int(&ini, "mjpeg", "qfactor", 1, 99, &app_config.mjpeg_qfactor);
    }

    parse_bool(&ini, "http_post", "enable", &app_config.http_post_enable);
    if (app_config.http_post_enable) {
        err = parse_param_value(
            &ini, "http_post", "host", app_config.http_post_host);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_param_value(
            &ini, "http_post", "url", app_config.http_post_url);
        if (err != CONFIG_OK)
            goto RET_ERR;

        err = parse_param_value(
            &ini, "http_post", "login", app_config.http_post_login);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_param_value(
            &ini, "http_post", "password", app_config.http_post_password);
        if (err != CONFIG_OK)
            goto RET_ERR;

        err = parse_int(
            &ini, "http_post", "width", 160, INT_MAX,
            &app_config.http_post_width);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "http_post", "height", 120, INT_MAX,
            &app_config.http_post_height);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "http_post", "interval", 1, INT_MAX,
            &app_config.http_post_interval);
        if (err != CONFIG_OK)
            goto RET_ERR;
        err = parse_int(
            &ini, "http_post", "qfactor", 1, 99, &app_config.http_post_qfactor);
        if (err != CONFIG_OK)
            goto RET_ERR;
    }

    free(ini.str);
    return CONFIG_OK;
RET_ERR:
    free(ini.str);
    return err;
}
