#include "audio_output.h"

#include <stdatomic.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "opl2.h"
#include "volume_control.h"
#include "waveshare_audio.h"

enum { AudioFrames = 256, OplReset = 256 };
static const char *const Tag = "stunts-audio";

struct OplCommand {
    uint16_t reg;
    uint8_t value;
    bool buffered;
};

static QueueHandle_t commands;
static i2s_chan_handle_t tx;
static opl2_chip chip;
static atomic_uint missedBuffers;
static atomic_int gainQ15 = kDefaultAudioGainQ15;

static bool onMissedBuffer(i2s_chan_handle_t channel, i2s_event_data_t *event, void *context)
{
    (void)channel;
    (void)event;
    (void)context;
    atomic_fetch_add_explicit(&missedBuffers, 1, memory_order_relaxed);
    return false;
}

static esp_err_t configureCodec(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = WaveshareAudioSda,
        .scl_io_num = WaveshareAudioScl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = WaveshareAudioAddress,
        .scl_speed_hz = 400000,
    };
    i2c_master_bus_handle_t bus;
    esp_err_t result = i2c_new_master_bus(&bus_config, &bus);
    if (result != ESP_OK)
        return result;

    i2c_master_dev_handle_t codec;
    result = i2c_master_bus_add_device(bus, &device_config, &codec);
    if (result == ESP_OK) {
        const uint8_t reset[] = {0x00, 0x1f};
        result = i2c_master_transmit(codec, reset, sizeof(reset), 20);
        if (result == ESP_OK)
            vTaskDelay(pdMS_TO_TICKS(20));
        const size_t setting_count = sizeof(kWaveshareAudioSettings) / sizeof(kWaveshareAudioSettings[0]);
        for (size_t i = 0; result == ESP_OK && i < setting_count; ++i) {
            result = i2c_master_transmit(codec, kWaveshareAudioSettings[i],
                                         sizeof(kWaveshareAudioSettings[i]), 20);
        }
        i2c_master_bus_rm_device(codec);
    }
    i2c_del_master_bus(bus);
    return result;
}

static esp_err_t startI2s(void)
{
    i2s_chan_config_t config = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    config.dma_frame_num = AudioFrames;
    config.auto_clear_after_cb = true;
    esp_err_t result = i2s_new_channel(&config, &tx, NULL);
    if (result != ESP_OK)
        return result;

    const i2s_std_config_t std_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(WaveshareAudioRate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = WaveshareAudioMclk,
            .bclk = WaveshareAudioBclk,
            .ws = WaveshareAudioWs,
            .dout = WaveshareAudioData,
            .din = I2S_GPIO_UNUSED,
        },
    };
    result = i2s_channel_init_std_mode(tx, &std_config);
    if (result == ESP_OK) {
        const i2s_event_callbacks_t events = {.on_send_q_ovf = onMissedBuffer};
        result = i2s_channel_register_event_callback(tx, &events, NULL);
    }
    if (result == ESP_OK)
        result = i2s_channel_enable(tx);
    if (result != ESP_OK)
        i2s_del_channel(tx);
    return result;
}

static void renderAudio(void *arg)
{
    (void)arg;
    int16_t mono[AudioFrames];
    int16_t stereo[AudioFrames * 2];
    bool playing = false;
    unsigned blocks = 0, worstRenderUs = 0;
    OPL2_Reset(&chip, WaveshareAudioRate);
    for (;;) {
        const int64_t begin = esp_timer_get_time();
        // Only this task owns the chip. Render a block even during game stalls.
        UBaseType_t pending = uxQueueMessagesWaiting(commands);
        struct OplCommand cmd;
        for (; pending && xQueueReceive(commands, &cmd, 0) == pdPASS; --pending) {
            if (cmd.reg == OplReset)
                OPL2_Reset(&chip, WaveshareAudioRate);
            else if (cmd.buffered)
                OPL2_WriteRegBuffered(&chip, cmd.reg, cmd.value);
            else
                OPL2_WriteReg(&chip, cmd.reg, cmd.value);
        }
        OPL2_GenerateStream(&chip, mono, AudioFrames);
        const int32_t gain = atomic_load_explicit(&gainQ15, memory_order_relaxed);
        for (size_t i = 0; i < AudioFrames; ++i) {
            stereo[2 * i] = (int32_t)mono[i] * gain / 32768;
            stereo[2 * i + 1] = stereo[2 * i];
        }
        const unsigned renderUs = esp_timer_get_time() - begin;
        if (renderUs > worstRenderUs)
            worstRenderUs = renderUs;
        size_t sent = 0;
        esp_err_t result = i2s_channel_write(tx, stereo, sizeof(stereo), &sent, 20);
        bool complete = result == ESP_OK && sent == sizeof(stereo);
        if (complete != playing) {
            gpio_set_level(WaveshareAudioAmp, complete);
            playing = complete;
        }
        ++blocks;
        if (blocks % 256 == 0) {
            const unsigned missed = atomic_exchange_explicit(&missedBuffers, 0, memory_order_relaxed);
            if (blocks == 256 || missed) {
                ESP_LOGI(Tag, "PCM blocks: worst synth %u us, missed DMA buffers %u",
                         worstRenderUs, missed);
            }
            worstRenderUs = 0;
        }
        // Leave a scheduler tick for the idle task even during buffer catch-up.
        if (!complete || blocks % 16 == 0)
            vTaskDelay(1);
    }
}

bool stuntsAudioReset(void)
{
    if (commands) {
        const struct OplCommand reset = {.reg = OplReset};
        xQueueSend(commands, &reset, portMAX_DELAY);
        return true;
    }

    esp_err_t result = configureCodec();
    if (result == ESP_OK)
        result = startI2s();
    if (result != ESP_OK) {
        ESP_LOGW(Tag, "Audio unavailable: %s", esp_err_to_name(result));
        return false;
    }
    commands = xQueueCreate(128, sizeof(struct OplCommand));
    if (!commands || xTaskCreatePinnedToCore(renderAudio, "stunts-audio", 4096, NULL, 4, NULL, 1) != pdPASS) {
        if (commands)
            vQueueDelete(commands);
        commands = NULL;
        i2s_channel_disable(tx);
        i2s_del_channel(tx);
        ESP_LOGW(Tag, "Audio unavailable: cannot start synthesis task");
        return false;
    }
    ESP_LOGI(Tag, "ES8311 ready, AdLib PCM at %d Hz, master volume %d/20",
             WaveshareAudioRate, kDefaultAudioVolume);
    return true;
}

void stuntsAudioRegister(uint8_t reg, uint8_t value, bool buffered)
{
    const struct OplCommand command = {.reg = reg, .value = value, .buffered = buffered};
    xQueueSend(commands, &command, portMAX_DELAY);
}

void stuntsAudioSetGain(int32_t gain)
{
    atomic_store_explicit(&gainQ15, gain, memory_order_relaxed);
}
