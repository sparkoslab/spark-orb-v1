// Audio both ways (firmware plan 1.4).
//  Up:   ES7210 (TDM, 16 kHz, 4 slots) -> mono (mic1 + mic2) / 2 -> silence gate (orbcore/orb_micgate.c) -> signed 64 ms
//        frames or quiet declarations on one websocket to your voice server (ws://hub:VOICE_PORT/mic). Local mic RMS drives the orb.
//        one channel, not three: the voice server only ever used the mic average and the
//        voice server cancels echo against its own reply audio, and the constant upload saturated a weak wireless link.
//  Down: the orb is an ordinary network player (ws://hub:VOICE_PORT/play?speaker=<room>&key=...): 44.1 kHz mono PCM16 ->
//        150 ms jitter buffer -> 10 ms framed chunks over UART (2 Mbit/s, one wire) to the QT Py bridge -> A2DP -> your Bluetooth speaker.
#include <string.h>
#include <math.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/i2s_tdm.h"
#include "driver/uart.h"
#include "esp_websocket_client.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "es7210_adc.h"
#include "orb_fw.h"
#include "orb_proto.h"
#include "orb_micgate.h"
#include "freertos/queue.h"

static const char *TAG = "audio";
#define FS_MIC 16000
#define MIC_N 1024                     // 64 ms
#define FS_OUT 44100
#define OUT_CHUNK 441                  // 10 ms
#define RING_S 1048576                 // ~23.8 s (2 MB PSRAM). 3 s overflowed: replies arrive up to 2x real time (6.0 s in 2.8 s) and the excess was DROPPED = skips
#define PREFILL (FS_OUT * 700 / 1000)  // 150 -> 700 ms: the TTS arrives in bursts; 150 ms underran 3x per reply (choppy)
#define BRIDGE_UART UART_NUM_1
#define BRIDGE_BAUD 2000000

static esp_codec_dev_handle_t mic_dev;
static i2s_chan_handle_t rx;
static esp_websocket_client_handle_t ws_mic, ws_play;
static int16_t *ring; static volatile uint32_t r_w, r_r;              // reply ring (samples), single producer/consumer
static volatile bool muted = true, playing, flush_req;   // flush is only ever done by out_task (the ring consumer)
static SemaphoreHandle_t mute_lock;
static uint16_t useq;
static SemaphoreHandle_t uart_lock;
extern volatile uint32_t AU_DROP;

static void uart_frame(uint8_t type, const void *p, uint16_t len) {
    static uint8_t buf[9 + ORB_U_MAX_PAYLOAD];
    if (!uart_lock) return;                                          // no voice server set: audio never started
    xSemaphoreTake(uart_lock, portMAX_DELAY);
    size_t n = orb_uart_frame(type, useq++, p, len, buf);
    uart_write_bytes(BRIDGE_UART, buf, n);
    xSemaphoreGive(uart_lock);
}
// tap 2 ("stop talking"): silence right now, here and in the bridge; the next turn starts clean
void audio_flush(void) { flush_req = true; }
void bridge_send_peer(void) { uart_frame(ORB_U_PEER, CFG.bt_peer, (uint16_t)strlen(CFG.bt_peer)); }

// ---------------- mic ----------------
static esp_err_t mic_open(void) {
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_frame_num = 256;
    if (!rx) {
        if (i2s_new_channel(&cc, NULL, &rx) != ESP_OK) { rx = NULL; ESP_LOGE(TAG, "mic I2S channel: no memory, mics stay off"); return ESP_FAIL; }
        i2s_tdm_config_t tc = {
            .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(FS_MIC),
            .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3),
            .gpio_cfg = {.mclk = PIN_I2S_MCLK, .bclk = PIN_I2S_BCLK, .ws = PIN_I2S_WS, .dout = I2S_GPIO_UNUSED, .din = PIN_I2S_DIN},
        };
        tc.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
        // a failed init here used to abort -> reboot loop the moment the feed lifted privacy; fail soft, mics stay off
        if (i2s_channel_init_tdm_mode(rx, &tc) != ESP_OK) { i2s_del_channel(rx); rx = NULL; ESP_LOGE(TAG, "mic I2S init: no DMA memory, mics stay off"); return ESP_FAIL; }
        audio_codec_i2s_cfg_t ic = {.port = I2S_NUM_0, .rx_handle = rx, .tx_handle = NULL};
        const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&ic);
        audio_codec_i2c_cfg_t i2c = {.port = I2C_NUM_0, .addr = ES7210_CODEC_DEFAULT_ADDR, .bus_handle = I2C_BUS};
        const audio_codec_ctrl_if_t *ctrl = audio_codec_new_i2c_ctrl(&i2c);
        es7210_codec_cfg_t ec = {.ctrl_if = ctrl, .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4};
        const audio_codec_if_t *codec = es7210_codec_new(&ec);
        esp_codec_dev_cfg_t dc = {.dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = codec, .data_if = data_if};
        mic_dev = esp_codec_dev_new(&dc);
        if (!mic_dev) { ESP_LOGE(TAG, "ES7210 not found"); return ESP_FAIL; }
    }
    esp_codec_dev_sample_info_t fs = {.sample_rate = FS_MIC, .channel = 4, .bits_per_sample = 16, .channel_mask = 0x0F};
    if (esp_codec_dev_open(mic_dev, &fs) != ESP_CODEC_DEV_OK) { ESP_LOGE(TAG, "ES7210 open failed"); return ESP_FAIL; }
    esp_codec_dev_set_in_gain(mic_dev, 30.0f);
    ESP_LOGI(TAG, "mics on (ES7210 TDM 4 x 16 kHz)");
    return ESP_OK;
}

static void mic_close(void) {
    if (mic_dev) esp_codec_dev_close(mic_dev);          // ES7210 powered down (its own power-down registers)
    ESP_LOGI(TAG, "mics off");
}

void audio_mute(bool m) {
    if (!mute_lock) return;
    xSemaphoreTake(mute_lock, portMAX_DELAY);
    if (m == muted) { xSemaphoreGive(mute_lock); return; }
    muted = m;
    if (m) {
        mic_close();
        if (ws_mic) esp_websocket_client_stop(ws_mic);
        if (ws_play) esp_websocket_client_stop(ws_play);
        flush_req = true;
    } else {
        mic_open();
        if (ws_mic) esp_websocket_client_start(ws_mic);
        if (ws_play) esp_websocket_client_start(ws_play);
    }
    xSemaphoreGive(mute_lock);
}

// after the voice server restarted, the mic socket never came back (esp websocket client gave up).
// Called once a second from feed_tick: unmuted and a stream down for 20 s -> stop + start that client.
void audio_ws_check(void) {
    static int down_mic, down_play;
    if (muted) { down_mic = down_play = 0; return; }
    if (xSemaphoreTake(mute_lock, 0) != pdTRUE) return;
    if (ws_mic && !esp_websocket_client_is_connected(ws_mic)) { if (++down_mic >= 20) { esp_websocket_client_stop(ws_mic); esp_websocket_client_start(ws_mic); down_mic = 0; ESP_LOGW(TAG, "mic socket down 20 s: restarted it"); } } else down_mic = 0;
    if (ws_play && !esp_websocket_client_is_connected(ws_play)) { if (++down_play >= 20) { esp_websocket_client_stop(ws_play); esp_websocket_client_start(ws_play); down_play = 0; ESP_LOGW(TAG, "player socket down 20 s: restarted it"); } } else down_play = 0;
    xSemaphoreGive(mute_lock);
}

// mic messages go through a queue to their own sender task, so the mic never stops reading while a write waits.
// A write that can't finish within its timeout makes the websocket client abort the socket (code 1006). lwIP retransmits on
// a 500 ms timer, so one lost packet stalls a write 1-1.5 s: with 1000 ms the orb dropped its mic socket
// within seconds of each pre-roll burst (~100/h vs ~3/h before). 5000 ms = the client's own
// network_timeout_ms (its measure of a dead link); the 64-slot queue (4.1 s of full frames) covers that wait.
#define MIC_SLOTS 64
#define MIC_SLOT_B (ORB_MIC_HDR + MIC_N * 2 + ORB_MIC_TAG)
#define MIC_SEND_MS 5000
static uint8_t *mic_slots; static uint32_t slot_w; static QueueHandle_t mic_q;
static uint8_t *mic_slot(void) { return mic_slots + (slot_w % MIC_SLOTS) * MIC_SLOT_B; }
// queue length MIC_SLOTS - 2: queued + the one being sent + the one being built never share a slot
static void mic_send(uint8_t *frame, size_t n) {
    uint32_t m = (slot_w % MIC_SLOTS) << 16 | (uint32_t)n;
    if (xQueueSend(mic_q, &m, 0) == pdTRUE) slot_w++;
}
// The queue is the pre-roll FIFO. When the gate opens, the 16 held frames + the current one (35 KB)
// are queued at once; written in one go they overran lwIP's 16 KB send buffer (TCP_SND_BUF) and stalled the write on any
// lossy moment. An earlier version never wrote more than 6 KB per 64 ms, so the sender keeps to that: at most 3 messages per
// 64 ms window, oldest first. A full pre-roll catches up in ~0.5 s; steady speech (1 frame per 64 ms) is never held back.
#define MIC_WIN_US 64000
#define MIC_PER_WIN 3
static void mic_tx_task(void *a) {
    uint32_t m; int64_t win = 0; int sent = 0;
    for (;;) {
        xQueueReceive(mic_q, &m, portMAX_DELAY);
        int64_t now = esp_timer_get_time();
        if (now - win >= MIC_WIN_US) { win = now; sent = 0; }
        else if (sent >= MIC_PER_WIN) { vTaskDelay(pdMS_TO_TICKS((win + MIC_WIN_US - now + 999) / 1000)); win = esp_timer_get_time(); sent = 0; }
        sent++;
        if (ws_mic && esp_websocket_client_is_connected(ws_mic))
            esp_websocket_client_send_bin(ws_mic, (const char *)(mic_slots + (m >> 16) * MIC_SLOT_B), (int)(m & 0xFFFF), pdMS_TO_TICKS(MIC_SEND_MS));
    }
}

static void mic_task(void *a) {
    int16_t *in = heap_caps_malloc(MIC_N * 4 * 2, MALLOC_CAP_SPIRAM), *mono = heap_caps_malloc(MIC_N * 2, MALLOC_CAP_SPIRAM);
    int16_t *pre = heap_caps_malloc(ORB_GATE_PRE * MIC_N * 2, MALLOC_CAP_SPIRAM); uint32_t pre_w = 0;   // pre-roll ring (held quiet frames)
    uint8_t *frame;
    uint32_t seq = 0; float slow_e = 1e-6f; orb_gate_t gate; bool was_up = false;
    for (;;) {
        if (muted || !mic_dev) { MIC_RMS = 0; vTaskDelay(pdMS_TO_TICKS(50)); continue; }
        if (esp_codec_dev_read(mic_dev, in, MIC_N * 4 * 2) != ESP_CODEC_DEV_OK) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        double e = 0;
        for (int i = 0; i < MIC_N; i++) {
            int16_t m1 = in[i * 4], m2 = in[i * 4 + 1];
            mono[i] = (int16_t)(((int32_t)m1 + m2) >> 1);          // the same average the voice server used to make from 3 channels
            float v = (m1 + m2) * (.5f / 32768.f); e += v * v;
        }
        float ms = (float)(e / MIC_N), rms = sqrtf(ms);
        MIC_RMS = rms;
        // beat for now-playing: energy against its own 2 s average (music in the room through the orb's mic)
        float en = ms; slow_e += (en - slow_e) * .03f; float b = en / (slow_e + 1e-9f) - 1.f;
        BEAT = b < 0 ? BEAT * .7f : (b > 1 ? 1.f : (b > BEAT ? b : BEAT * .7f));
        if (!ws_mic || !esp_websocket_client_is_connected(ws_mic)) { was_up = false; continue; }
        if (!was_up) { orb_gate_init(&gate); pre_w = 0; xQueueReset(mic_q); was_up = true; }      // a new socket = a new stream at the voice server
        orb_gate_act_t g = orb_gate_step(&gate, ms, playing);
        if (g.declare) {
            float lv = sqrtf(gate.floor_e) * 32768.f * 16.f;
            frame = mic_slot(); mic_send(frame, orb_mic_quiet(CFG.key, sizeof CFG.key, seq++, g.declare, (uint16_t)(lv > 65535.f ? 65535.f : lv), frame));
        }
        for (int k = g.flush; k > 0; k--) {
            frame = mic_slot(); mic_send(frame, orb_mic_frame(CFG.key, sizeof CFG.key, seq++, pre + ((pre_w - k) % ORB_GATE_PRE) * MIC_N, MIC_N, 1, frame));
        }
        if (g.send) { frame = mic_slot(); mic_send(frame, orb_mic_frame(CFG.key, sizeof CFG.key, seq++, mono, MIC_N, 1, frame)); }
        if (g.hold) { memcpy(pre + (pre_w % ORB_GATE_PRE) * MIC_N, mono, MIC_N * 2); pre_w++; }
    }
}

// ---------------- player ----------------
static void play_evt(void *arg, esp_event_base_t b, int32_t id, void *d) {
    esp_websocket_event_data_t *e = d;
    if (id == WEBSOCKET_EVENT_CONNECTED) ESP_LOGI(TAG, "player connected as speaker '%s'", CFG.room);
    if (id != WEBSOCKET_EVENT_DATA || muted) return;
    if (e->op_code == 0x2 || (e->op_code == 0x0 && e->payload_offset > 0)) {      // binary (or its continuation)
        const int16_t *s = (const int16_t *)e->data_ptr; int n = e->data_len / 2;
        for (int i = 0; i < n; i++) { if (r_w - r_r < RING_S) ring[r_w++ & (RING_S - 1)] = s[i]; else AU_DROP++; }
    } else if (e->op_code == 0x1 && e->payload_offset == 0 && e->data_len < 200) {
        char t[200]; memcpy(t, e->data_ptr, e->data_len); t[e->data_len] = 0;     // ws data is not NUL-terminated
        if (strstr(t, "\"flush\"")) flush_req = true;
        else if (strstr(t, "\"gain\"")) {
            const char *v = strstr(t, "\"v\""); float g = v ? strtof(v + 4, NULL) : 1.f;
            uint16_t q = (uint16_t)(g < 0 ? 0 : g > 4 ? 1024 : g * 256); uart_frame(ORB_U_GAIN, &q, 2);
        }
    }
}

volatile uint32_t AU_CHUNKS, AU_UNDER, AU_LATE, AU_RESET, AU_UART_MAX_US, AU_DROP;   // playback health (status line)

static void out_task(void *a) {
    static int16_t chunk[OUT_CHUNK];
    int64_t next = esp_timer_get_time(); int idle = 0;
    for (;;) {
        next += 10000; int64_t now = esp_timer_get_time();
        if (next > now) vTaskDelay(pdMS_TO_TICKS((next - now) / 1000) ? pdMS_TO_TICKS((next - now) / 1000) : 1);
        else if (now - next > 100000) { next = now; if (playing) AU_RESET++; }
        else if (playing && now - next > 15000) AU_LATE++;
        if (flush_req) { flush_req = false; r_r = r_w; playing = false; uart_frame(ORB_U_FLUSH, NULL, 0); }
        uint32_t have = r_w - r_r;
        if (!playing && have >= PREFILL) playing = true;
        if (playing && have >= OUT_CHUNK) {
            double e = 0;
            for (int i = 0; i < OUT_CHUNK; i++) { chunk[i] = ring[r_r++ & (RING_S - 1)]; float v = chunk[i] / 32768.f; e += v * v; }
            { int64_t u0 = esp_timer_get_time(); uart_frame(ORB_U_PCM, chunk, sizeof chunk); uint32_t du = (uint32_t)(esp_timer_get_time() - u0); if (du > AU_UART_MAX_US) AU_UART_MAX_US = du; AU_CHUNKS++; }
            OUT_RMS = sqrtf((float)(e / OUT_CHUNK));
            idle = 0;
        } else {
            if (playing && have < OUT_CHUNK) { playing = false; AU_UNDER++; }       // underrun: re-prefill
            OUT_RMS *= .8f;
            if (++idle % 20 == 0) uart_frame(ORB_U_KEEP, NULL, 0);                  // the bridge keeps the speaker awake itself
            if (idle % 1000 == 0) bridge_send_peer();                               // re-announce the speaker every 10 s
        }
    }
}

void audio_start(void) {
    uart_lock = xSemaphoreCreateMutex(); mute_lock = xSemaphoreCreateMutex();
    ring = heap_caps_malloc(sizeof(int16_t) * RING_S, MALLOC_CAP_SPIRAM);
    uart_config_t uc = {.baud_rate = BRIDGE_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
                        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
    uart_driver_install(BRIDGE_UART, 256, 8192, 0, NULL, 0);
    uart_param_config(BRIDGE_UART, &uc);
    uart_set_pin(BRIDGE_UART, PIN_BRIDGE_TX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    bridge_send_peer();
    char uri[200];
    snprintf(uri, sizeof uri, "ws://%s:%d/mic?room=%s&id=%s", CFG.hub, ORB_VOICE_PORT, CFG.room, CFG.orb_id);
    esp_websocket_client_config_t mc = {.uri = uri, .buffer_size = 1024, .reconnect_timeout_ms = 2000, .network_timeout_ms = 5000, .ping_interval_sec = 10, .task_prio = 17};   // default prio 5 starved under the 60 fps render (prio 18 on both cores)
    ws_mic = esp_websocket_client_init(&mc);
    snprintf(uri, sizeof uri, "ws://%s:%d/play?speaker=%s&key=%s", CFG.hub, ORB_VOICE_PORT, CFG.room, CFG.player_key);
    esp_websocket_client_config_t pc = {.uri = uri, .buffer_size = 8192, .reconnect_timeout_ms = 2000, .network_timeout_ms = 5000, .ping_interval_sec = 15, .task_prio = 17};   // replies arrived at 0.56x real time + dropped = choppy
    ws_play = esp_websocket_client_init(&pc);
    esp_websocket_register_events(ws_play, WEBSOCKET_EVENT_ANY, play_evt, NULL);
    mic_slots = heap_caps_malloc(MIC_SLOTS * MIC_SLOT_B, MALLOC_CAP_SPIRAM); mic_q = xQueueCreate(MIC_SLOTS - 2, sizeof(uint32_t));
    xTaskCreatePinnedToCore(mic_tx_task, "mictx", 4096, NULL, 19, NULL, 0);   // 15 -> 19, above the render (18): at 15 it starved while the orb animated speech (gate forced open); it only blocks on the socket
    xTaskCreatePinnedToCore(mic_task, "mic", 6144, NULL, 16, NULL, 0);   // 12 -> 19, below the render (18) it lost mic reads while speaking
    xTaskCreatePinnedToCore(out_task, "out", 4096, NULL, 21, NULL, 0);   // 14 -> 21, the 10 ms bridge cadence starved under the prio-18 render = choppy
    // streams start when the feed lifts privacy (audio_mute(false)); the orb never listens before the hub says so
}
