#include <cstdio>
#include "arcade_log.h"
#include <algorithm>
#include <atomic>
#include "driver/uart.h"
#include "esp_timer.h"
#include <gamepad_host.h>
#include <arcade_boot.h>
#include <idle_demo_timer.h>
#include "volume_control.h"
#include "matrix_hooks.h"
extern "C" {
#include "esp_input.h"
int matrixInputInMenu(void);
}
static GamepadLink::Host host;
static GamepadLink::Parser parser;
static bool initialized;
static VolumeControl volume;
static IdleDemoTimer idle;
static ArcadeExitHold exitHold;
static bool bootDemo, gameStarted;
extern "C" int matrixDemoShowing(void);
extern "C" void matrixStartDemos(void);
extern "C" void matrixArcadeBoot(void) { bootDemo=ArcadeBoot::enterGame(ArcadeBoot::Game::Quake); ArcadeLog::init(); }
extern "C" int matrixBootWantsDemo(void) { return bootDemo; }
extern "C" void matrixIdleStarted(void) { idle.start(esp_timer_get_time()/1000);gameStarted=true; }

static std::atomic<int32_t> gain{kDefaultAudioGainQ15};
extern "C" int32_t matrixAudioGain(void) { return gain.load(std::memory_order_relaxed); }
static int axis(int x, int dead=64) {
    int a=std::min(512,std::abs(x));
    if(a<=dead) return 0;
    return (x<0?-1:1)*(a-dead)*127/(512-dead);
}
extern "C" void matrixReadInput(void) {
    if(!initialized) {
        uart_config_t cfg={};cfg.baud_rate=115200;cfg.data_bits=UART_DATA_8_BITS;
        cfg.parity=UART_PARITY_DISABLE;cfg.stop_bits=UART_STOP_BITS_1;cfg.source_clk=UART_SCLK_DEFAULT;
        ESP_ERROR_CHECK(uart_param_config(UART_NUM_1,&cfg));
        ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1,45,46,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));
        ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1,4096,0,0,nullptr,0));
        initialized=true;
    }
    uint32_t now=esp_timer_get_time()/1000;
    uint8_t bytes[512];int n=uart_read_bytes(UART_NUM_1,bytes,sizeof(bytes),0);
    static bool previousColorButton;
    for (int i = 0; i < n; ++i) {
        GamepadLink::Frame received;
        if (!parser.feed(bytes[i], received)) continue;
        host.receive(received, now);
        if (received.type != GamepadLink::State) continue;
        const bool pressed = host.input(now).buttons & (1u << 8);
        if (pressed && !previousColorButton) matrixToggleColorCurve();
        previousColorButton = pressed;
    }
    if (!host.ready(now)) previousColorButton = false;
    GamepadLink::Frame f;
    if(host.poll(now,f)) { uint8_t wire[GamepadLink::kMaxWire];size_t count=GamepadLink::encode(f,wire,sizeof(wire));uart_write_bytes(UART_NUM_1,wire,count); }
    auto s=host.input(now);uint32_t buttons=0;
    const bool active = (s.flags & 3)==3 && (s.buttons || s.misc || s.dpad || s.l2>=256 || s.r2>=256 ||
        std::abs(s.lx)>=160 || std::abs(s.ly)>=160 || std::abs(s.rx)>64 || std::abs(s.ry)>128);
    if(exitHold.update(host.ready(now)&&(s.misc&4),now)) ArcadeBoot::menu();
    static bool previousPhoto, leftArmed, rightArmed;
    static uint32_t releasedAt;
    constexpr uint32_t rightStickButton = 1u << 9;
    constexpr int photoDeadzone = 160;
    const bool photo = host.ready(now) && (s.buttons & rightStickButton);
    if (photo && !previousPhoto && matrixPhotoToggle()) {
        idle.start(now);
        leftArmed = rightArmed = false;
    }
    if (previousPhoto && !photo) releasedAt = now;
    previousPhoto = photo;
    if (matrixPhotoActive()) {
        const bool settled = host.ready(now) && !photo && now - releasedAt >= 120;
        const int lx = axis(s.lx, photoDeadzone), ly = axis(s.ly, photoDeadzone);
        const int rx = axis(s.rx, photoDeadzone), ry = axis(s.ry, photoDeadzone);
        if (!host.ready(now)) leftArmed = rightArmed = false;
        // A stick click can deflect the axes. Arm each stick only after it returns to center.
        if (settled && lx == 0 && ly == 0) leftArmed = true;
        if (settled && rx == 0 && ry == 0) rightArmed = true;
        const bool move = settled && leftArmed;
        const bool look = settled && rightArmed;
        const bool up = (s.buttons & (1u << 7)) && s.r2 >= 256;
        const bool down = (s.buttons & (1u << 6)) && s.l2 >= 256;
        matrixPhotoInput(move ? lx : 0, move ? ly : 0, look ? rx : 0, look ? ry : 0,
                         settled ? int(up) - int(down) : 0);
        matrixSetInput(0, 0, 0, 0, 0);
        return;
    }
    if(gameStarted && idle.poll(now,active,matrixDemoShowing())) matrixStartDemos();

    const auto set=[&](int gp,bool on){if(on)buttons|=1u<<gp;};
    set(GP_A,s.buttons&1);set(GP_B,s.buttons&2);set(GP_X,s.buttons&((1<<2)|(1<<5)));
    set(GP_Y,s.buttons&(1<<3));set(GP_LT,s.l2>=256);set(GP_RT,s.r2>=256);
    set(GP_START,s.misc&4);set(GP_SELECT,s.misc&2);
    bool menu=matrixInputInMenu();
    if(volume.update(s.dpad,!menu&&host.ready(now),now)) {
        gain.store(VolumeControl::gainQ15(volume.level()),std::memory_order_relaxed);
        ArcadeLog::print("VOLUME: %u/20\n",volume.level());
    }
    set(GP_UP,menu&&(s.dpad&1));set(GP_DOWN,menu&&(s.dpad&2));
    set(GP_LEFT,s.dpad&8);set(GP_RIGHT,s.dpad&4);
    matrixSetInput(buttons,axis(s.lx),axis(s.ly),axis(s.rx),axis(s.ry,128));
    static uint32_t report;
    if(now-report>=5000){report=now;ArcadeLog::print("GAMEPAD: ready=%u states=%u ack=%u bad=%u\n",host.ready(now),host.states,host.acknowledged,parser.rejected);}
}
