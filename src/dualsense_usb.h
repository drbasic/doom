#pragma once

#include <Arduino.h>
#include <IDoomInput.h>
#include <usb/usb_host.h>
#include "dualsense_report.h"

// One USB client and both event pumps live in the same task. Only button
// snapshots cross to the Doom task, protected by a short critical section.
class DualSenseUsb final : public IDoomInput {
public:
    bool start();
    void begin() override { start(); }
    void update() override;
    bool down(DoomButton b) override { return current_ & buttonMask(b); }
    bool pressed(DoomButton b) override { return (current_ & ~previous_) & buttonMask(b); }
    bool released(DoomButton b) override { return (previous_ & ~current_) & buttonMask(b); }

private:
    static uint32_t buttonMask(DoomButton b) { return uint32_t(1) << static_cast<unsigned>(b); }
    static void task(void* context);
    static void event(const usb_host_client_event_msg_t* message, void* context);
    static void received(usb_transfer_t* transfer);
    void run();
    void open(uint8_t address);
    void close();
    void publish(uint32_t buttons);

    portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
    uint32_t snapshot_ = 0, reportTime_ = 0;
    uint32_t current_ = 0, previous_ = 0;
    usb_host_client_handle_t client_ = nullptr;
    usb_device_handle_t device_ = nullptr;
    usb_transfer_t* transfer_ = nullptr;
    TaskHandle_t task_ = nullptr;
    int interface_ = -1;
    uint8_t address_ = 0, endpoint_ = 0;
    bool gone_ = false, stopping_ = false, inFlight_ = false, recover_ = false;
};
