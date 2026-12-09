#include <Arduino.h>
#include <Bluepad32.h>
#include <gamepad_link.h>

namespace Link = GamepadLink;
namespace {
constexpr int kStatusLed = 2;
constexpr int kUartRx = 16, kUartTx = 17;
HardwareSerial gameUart(2);
ControllerPtr controller = nullptr;
Link::Parser uartParser;
Link::Commands commands;
Link::InputState sample;
uint32_t bootId, lastState = 0, lastHello = 0, lastPrint = 0, lastUartByte = 0;
uint32_t receivedFrames = 0, sentFrames = 0, appliedActions = 0, droppedFrames = 0;
uint16_t txSequence = 0;
uint8_t battery = Link::kBatteryUnknown, lastBattery = Link::kBatteryUnknown;
uint32_t lastBatteryTime = 0;
bool sampleValid = false, stateDue = true;
char consoleLine[128];
size_t consoleLength = 0;
bool consoleOverflow = false;

bool connected() { return controller && controller->isConnected(); }
bool fresh(uint32_t now) {
    return connected() && sampleValid && uint32_t(now - sample.sampleMs) < Link::kInputTimeoutMs;
}

void sendFrame(const Link::Frame& frame, bool console = false) {
    uint8_t wire[Link::kMaxWire];
    const size_t size = Link::encode(frame, wire, sizeof(wire));
    if (!size) return;
    if (gameUart.availableForWrite() >= static_cast<int>(size)) {
        gameUart.write(wire, size);
        ++sentFrames;
    } else ++droppedFrames; // Never block Bluetooth processing on the game link.
    if (console) {
        Serial.print("FRAME ");
        for (size_t i = 0; i < size; ++i) Serial.printf("%02x", wire[i]);
        Serial.println();
    }
}

Link::Frame helloFrame() {
    Link::Frame frame;
    frame.type = Link::Hello; frame.sequence = txSequence++; frame.length = 10;
    frame.payload[0] = 1; frame.payload[1] = 1; frame.payload[2] = 0; // receiver firmware 1.1.0
    frame.payload[3] = Link::kMaxPayload;
    Link::write32(frame.payload + 4, bootId);
    Link::write16(frame.payload + 8, 15); // input, rumble, RGB, battery
    return frame;
}

Link::Frame currentState(uint32_t now) {
    Link::InputState state = sample;
    state.flags = connected() ? Link::Connected : 0;
    if (fresh(now)) state.flags |= Link::Fresh;
    else {
        state.dpad = 0; state.buttons = state.misc = 0;
        state.lx = state.ly = state.rx = state.ry = 0;
        state.l2 = state.r2 = 0;
    }
    return Link::stateFrame(state, txSequence++);
}

void handleCommand(const Link::Frame& frame, bool console) {
    Link::Action action;
    const Link::Frame reply = commands.handle(frame, fresh(millis()), millis(), action);
    if (action.type == Link::Rumble) {
        if (connected()) controller->playDualRumble(0, action.durationMs, action.weak, action.strong);
        ++appliedActions;
    } else if (action.type == Link::Color) {
        if (connected()) controller->setColorLED(action.red, action.green, action.blue);
        ++appliedActions;
    }
    sendFrame(reply, console);
}

void onConnected(ControllerPtr device) {
    const auto properties = device->getProperties();
    // The class is filled by the first input report, after this callback.
    if (properties.vendor_id != 0x054c || properties.product_id != 0x0ce6 || controller) {
        Serial.printf("IGNORED: %s VID=%04x PID=%04x\n", device->getModelName().c_str(),
                      properties.vendor_id, properties.product_id);
        device->disconnect();
        return;
    }
    controller = device;
    sampleValid = false;
    stateDue = true;
    device->setColorLED(0, 0, 0);
    digitalWrite(kStatusLed, HIGH);
    Serial.printf("CONNECTED: %s VID=%04x PID=%04x\n", device->getModelName().c_str(),
                  properties.vendor_id, properties.product_id);
}

void onDisconnected(ControllerPtr device) {
    if (controller != device) return;
    controller = nullptr;
    sampleValid = false;
    commands.disconnected();
    stateDue = true;
    digitalWrite(kStatusLed, LOW);
    Serial.println("DISCONNECTED: press PS to reconnect.");
}

void captureInput(uint32_t now) {
    if (!connected() || !controller->isGamepad() || !controller->hasData()) return;
    sample.flags = Link::Connected | Link::Fresh;
    sample.dpad = controller->dpad();
    sample.buttons = controller->buttons(); sample.misc = controller->miscButtons();
    sample.lx = controller->axisX(); sample.ly = controller->axisY();
    sample.rx = controller->axisRX(); sample.ry = controller->axisRY();
    sample.l2 = controller->brake(); sample.r2 = controller->throttle();
    // Bluepad32 stores a DualSense's battery step as 25 * step + 1, from 0 to 10.
    const uint8_t reported = controller->battery();
    battery = reported == 0 ? Link::kBatteryUnknown : uint8_t((reported - 1) / 25 * 10);
    sample.sampleMs = now;
    ++sample.sampleSequence;
    sampleValid = true;
}

void printStatus() {
    Serial.printf("STATUS connected=%u fresh=%u host=%u samples=%u actions=%u rx=%u bad=%u tx=%u drop=%u\n",
                  connected(), fresh(millis()), commands.hostAlive(millis()), sample.sampleSequence,
                  appliedActions, receivedFrames, uartParser.rejected, sentFrames, droppedFrames);
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void consoleCommand() {
    consoleLine[consoleLength] = 0;
    if (!strcmp(consoleLine, "status")) {
        printStatus(); sendFrame(helloFrame(), true); sendFrame(currentState(millis()), true);
    } else if (!strcmp(consoleLine, "f") || !strcmp(consoleLine, "forget")) {
        if (connected()) { controller->playDualRumble(0, 0, 0, 0); controller->disconnect(); }
        BP32.forgetBluetoothKeys();
        BP32.enableNewBluetoothConnections(true);
        Serial.println("PAIRING RESET: hold Create + PS.");
    } else if (!strncmp(consoleLine, "packet ", 7)) {
        // Diagnostic tunnel into the same decoder and command handler as UART2.
        const size_t chars = consoleLength - 7;
        uint8_t wire[Link::kMaxWire];
        bool valid = !(chars % 2) && chars >= 2 && chars / 2 <= sizeof(wire);
        for (size_t i = 0; valid && i < chars / 2; ++i) {
            const int hi = hexDigit(consoleLine[7 + i * 2]), lo = hexDigit(consoleLine[8 + i * 2]);
            if (hi < 0 || lo < 0) valid = false;
            else wire[i] = (hi << 4) | lo;
        }
        Link::Frame frame;
        if (valid && wire[chars / 2 - 1] == 0 && Link::decode(wire, chars / 2 - 1, frame))
            handleCommand(frame, true);
        else Serial.println("ERROR invalid packet");
    } else if (consoleLength) Serial.println("ERROR use status, forget, or packet HEX");
}

void pollConsole() {
    for (unsigned n = 0; n < 128 && Serial.available(); ++n) {
        const char c = Serial.read();
        if (c == '\r') continue;
        if (c == '\n') {
            if (!consoleOverflow) consoleCommand();
            else Serial.println("ERROR console line too long");
            consoleLength = 0; consoleOverflow = false;
        } else if (consoleLength + 1 < sizeof(consoleLine) && !consoleOverflow)
            consoleLine[consoleLength++] = c;
        else consoleOverflow = true;
    }
}
} // namespace

void setup() {
    Serial.begin(115200);
    pinMode(kStatusLed, OUTPUT);
    digitalWrite(kStatusLed, LOW);
    gameUart.setRxBufferSize(512);
    gameUart.begin(115200, SERIAL_8N1, kUartRx, kUartTx);
    bootId = esp_random();
    Serial.printf("\nDUALSENSE RECEIVER 1.1.0: %s\n", BP32.firmwareVersion());
    Serial.println("GAMEPAD LINK v1: UART2 RX=16 TX=17, 115200 8N1, COBS/CRC16");
    BP32.setup(onConnected, onDisconnected);
    BP32.enableVirtualDevice(false);
    BP32.enableNewBluetoothConnections(true);
    Serial.println("PAIRING READY: hold Create + PS, or press PS to reconnect.");
    Serial.println("USB commands (newline terminated): status, forget, packet HEX");
    sendFrame(helloFrame());
}

void loop() {
    if (BP32.update()) captureInput(millis());
    uint32_t now = millis();
    if (uint32_t(now - lastUartByte) > 20) uartParser.reset();
    for (unsigned n = 0; n < 128 && gameUart.available(); ++n) {
        const uint8_t byte = gameUart.read();
        lastUartByte = now;
        Link::Frame frame;
        if (uartParser.feed(byte, frame)) { ++receivedFrames; handleCommand(frame, false); }
    }
    pollConsole();
    now = millis(); // Commands may have started an effect after the loop's initial timestamp.
    if (commands.shouldStop(now, fresh(now))) {
        if (connected()) controller->playDualRumble(0, 0, 0, 0);
        Serial.println("OUTPUT STOP: effect ended, input stale or host heartbeat lost");
    }
    if (stateDue || uint32_t(now - lastState) >= Link::kStatePeriodMs) {
        sendFrame(currentState(now));
        lastState = now; stateDue = false;
    }
    if (uint32_t(now - lastHello) >= 1000) { sendFrame(helloFrame()); lastHello = now; }
    const uint8_t charge = fresh(now) ? battery : Link::kBatteryUnknown;
    if (charge != lastBattery || uint32_t(now - lastBatteryTime) >= 1000) {
        sendFrame(Link::batteryFrame(charge, txSequence++));
        lastBattery = charge;
        lastBatteryTime = now;
    }
    if (fresh(now) && uint32_t(now - lastPrint) >= 500) {
        lastPrint = now;
        Serial.printf("INPUT: L=%d,%d R=%d,%d L2=%u R2=%u dpad=%02x buttons=%04x misc=%04x\n",
                      sample.lx, sample.ly, sample.rx, sample.ry, sample.l2, sample.r2,
                      sample.dpad, sample.buttons, sample.misc);
    }
    delay(1);
}
