#ifdef DOOM_UART_DUALSENSE
#include "dualsense_uart.h"
#ifdef DOOM_MULTIGAME
#include <arcade_boot.h>
#include <idle_demo_timer.h>
#endif
extern "C" {
#include <doomstat.h>
#include <m_menu.h>
}

void DualSenseUart::begin() {
    host_ = GamepadLink::Host(static_cast<uint16_t>(esp_random()));
    uart_.setRxBufferSize(1024);
    uart_.begin(115200, SERIAL_8N1, 46, 45);
    Serial.println("GAMEPAD: UART1 RX=46 TX=45, 115200 8N1, GamepadLink v1");
}

void DualSenseUart::service() {
    const uint32_t now = millis();
    if (uint32_t(now - lastByte_) > 20) parser_.reset();
    for (unsigned n = 0; n < 512 && uart_.available(); ++n) {
        const uint8_t byte = uart_.read();
        lastByte_ = now;
        GamepadLink::Frame frame;
        if (parser_.feed(byte, frame)) host_.receive(frame, now);
    }
    GamepadLink::Frame frame;
    if (host_.poll(now, frame)) {
        uint8_t wire[GamepadLink::kMaxWire];
        const size_t size = GamepadLink::encode(frame, wire, sizeof(wire));
        if (uart_.availableForWrite() >= static_cast<int>(size)) uart_.write(wire, size);
        // A full TX queue is retried by Host with the same sequence number.
    }
    const bool available = host_.ready(now);
#ifdef DOOM_MULTIGAME
    static ArcadeExitHold exitHold;
    if (exitHold.update(available && (host_.input(now).misc & 4), now)) ArcadeBoot::menu();
#endif
    if (GamepadButtons::activity(host_.input(now))) userActivity_ = true;
    if (available != wasReady_) {
        Serial.println(available ? "GAMEPAD: ready, controls enabled" : "GAMEPAD: lost input, controls released");
        wasReady_ = available;
    }
    if (uint32_t(now - lastReport_) >= 5000) {
        lastReport_ = now;
        Serial.printf("GAMEPAD: ready=%u states=%u ack=%u retry=%u failed=%u bad=%u boots=%u\n",
                      available, host_.states, host_.acknowledged, host_.retries,
                      host_.failures, parser_.rejected, host_.boots);
    }
}

void DualSenseUart::update() {
    service();
    previous_ = current_;
    const uint32_t now = millis();
    const bool navigation = menuactive || demoplayback || gamestate != GS_LEVEL;
    auto input = host_.input(now);
    const bool volumeEnabled = !menuactive && (demoplayback || gamestate == GS_LEVEL) && host_.ready(now);
    volume_.update(input.dpad, volumeEnabled, now);
    // Volume keys must not open the menu or interrupt demo playback.
    if (volumeEnabled) input.dpad &= ~uint8_t(3);
    current_ = buttons_.update(input, navigation);
    repeated_ = menuRepeat_.update(current_, navigation, now);
}
#endif
