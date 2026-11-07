#ifdef DOOM_USB_DUALSENSE
#include "dualsense_usb.h"

bool DualSenseUsb::start() {
    if (task_) return true;
    usb_host_config_t config = {};
    config.intr_flags = ESP_INTR_FLAG_LEVEL1;
    const esp_err_t error = usb_host_install(&config);
    if (error != ESP_OK) {
        Serial.printf("USB host install: %s\n", esp_err_to_name(error));
        return false;
    }
    if (xTaskCreate(task, "dualsense", 4096, this, 2, &task_) != pdPASS) {
        usb_host_uninstall();
        return false;
    }
    return true;
}

void DualSenseUsb::publish(uint32_t buttons) {
    portENTER_CRITICAL(&lock_);
    snapshot_ = buttons;
    reportTime_ = millis();
    portEXIT_CRITICAL(&lock_);
}

void DualSenseUsb::update() {
    previous_ = current_;
    portENTER_CRITICAL(&lock_);
    // Release controls even if a controller stops sending without disconnecting.
    current_ = millis() - reportTime_ <= 250 ? snapshot_ : 0;
    portEXIT_CRITICAL(&lock_);
}

void DualSenseUsb::task(void* context) {
    static_cast<DualSenseUsb*>(context)->run();
}

void DualSenseUsb::event(const usb_host_client_event_msg_t* message, void* context) {
    auto& self = *static_cast<DualSenseUsb*>(context);
    if (message->event == USB_HOST_CLIENT_EVENT_NEW_DEV && !self.device_) {
        self.address_ = message->new_dev.address;
    } else if (message->event == USB_HOST_CLIENT_EVENT_DEV_GONE &&
               message->dev_gone.dev_hdl == self.device_) {
        self.gone_ = true;
        self.publish(0);
    }
}

void DualSenseUsb::received(usb_transfer_t* transfer) {
    auto& self = *static_cast<DualSenseUsb*>(transfer->context);
    self.inFlight_ = false;
    if (self.gone_) return;
    if (transfer->status == USB_TRANSFER_STATUS_COMPLETED) {
        uint32_t buttons;
        if (decodeDualSenseUsb(transfer->data_buffer, transfer->actual_num_bytes, buttons))
            self.publish(buttons);
    } else {
        self.publish(0);
        self.recover_ = true;
        Serial.printf("DualSense USB transfer status=%d\n", transfer->status);
    }
}

void DualSenseUsb::open(uint8_t address) {
    if (usb_host_device_open(client_, address, &device_) != ESP_OK) return;
    const usb_device_desc_t* deviceDesc = nullptr;
    const usb_config_desc_t* config = nullptr;
    if (usb_host_get_device_descriptor(device_, &deviceDesc) != ESP_OK) { close(); return; }
    Serial.printf("USB device %04x:%04x\n", deviceDesc->idVendor, deviceDesc->idProduct);
    if (deviceDesc->idVendor != 0x054c || deviceDesc->idProduct != 0x0ce6 ||
        usb_host_get_active_config_descriptor(device_, &config) != ESP_OK) {
        Serial.println("Need Sony DualSense 054c:0ce6");
        close();
        return;
    }
    // DualSense is a composite audio + HID device. Claim only HID alt 0;
    // the audio interfaces and their isochronous endpoints remain unused.
    int candidate = -1;
    const auto* bytes = reinterpret_cast<const uint8_t*>(config);
    for (size_t offset = config->bLength; offset + 2 <= config->wTotalLength;) {
        const uint8_t* d = bytes + offset;
        if (d[0] < 2 || offset + d[0] > config->wTotalLength) break;
        if (d[1] == 4 && d[0] >= 9) candidate = d[5] == 3 && d[3] == 0 ? d[2] : -1;
        if (candidate >= 0 && d[1] == 5 && d[0] >= 7 &&
            (d[2] & 0x80) && (d[3] & 3) == 3 && d[4] == 64 && d[5] == 0) {
            if (usb_host_interface_claim(client_, device_, candidate, 0) != ESP_OK) break;
            interface_ = candidate;
            endpoint_ = d[2];
            if (usb_host_transfer_alloc(64, 0, &transfer_) != ESP_OK) break;
            transfer_->device_handle = device_;
            transfer_->bEndpointAddress = endpoint_;
            transfer_->num_bytes = 64;
            transfer_->callback = received;
            transfer_->context = this;
            Serial.println("DualSense USB ready");
            return;
        }
        offset += d[0];
    }
    Serial.println("DualSense HID interface init failed");
    close();
}

void DualSenseUsb::close() {
    // Called only after all transfer callbacks have been delivered.
    publish(0);
    usb_host_transfer_free(transfer_);
    transfer_ = nullptr;
    if (interface_ >= 0) usb_host_interface_release(client_, device_, interface_);
    interface_ = -1;
    if (device_) usb_host_device_close(client_, device_);
    device_ = nullptr;
    gone_ = stopping_ = recover_ = false;
}

void DualSenseUsb::run() {
    usb_host_client_config_t config = {};
    config.max_num_event_msg = 8;
    config.async.client_event_callback = event;
    config.async.callback_arg = this;
    if (usb_host_client_register(&config, &client_) != ESP_OK) {
        Serial.println("USB client register failed");
        vTaskDelete(nullptr);
        return;
    }
    Serial.println("USB host ready; connect DualSense");
    for (;;) {
        uint32_t flags;
        usb_host_lib_handle_events(0, &flags);
        usb_host_client_handle_events(client_, 0);
        if (gone_) {
            if (!stopping_ && transfer_) {
                usb_host_endpoint_halt(device_, endpoint_);
                usb_host_endpoint_flush(device_, endpoint_);
                stopping_ = true;
            }
            if (!inFlight_) { close(); Serial.println("DualSense disconnected"); }
        } else if (address_ && !device_) {
            const uint8_t address = address_;
            address_ = 0;
            open(address);
        } else if (transfer_ && !inFlight_) {
            if (recover_) {
                usb_host_endpoint_halt(device_, endpoint_);
                usb_host_endpoint_flush(device_, endpoint_);
                usb_host_endpoint_clear(device_, endpoint_);
                recover_ = false;
            }
            const esp_err_t error = usb_host_transfer_submit(transfer_);
            if (error == ESP_OK) inFlight_ = true;
            else {
                Serial.printf("DualSense submit: %s; reconnect controller\n", esp_err_to_name(error));
                gone_ = true;
                publish(0);
            }
        }
        vTaskDelay(1);
    }
}
#endif
