#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <gamepad_host.h>
#include <arcade_boot.h>
#include <idle_demo_timer.h>
#include "portrait_panel_layout.h"
#include "sd_transfer.h"
extern "C" const uint8_t font8x8_basic[128][8];
static MatrixPanel_I2S_DMA *panel;
static uint8_t *wire;
static uint8_t usbBytes[4096];
static uint16_t xMap[384],yMap[64],palette[256];
static void pixel(int x,int y,int color){if(x>=0&&x<192&&y>=0&&y<128)wire[portraitPanelChainWireIndex(x,y,3)]=color;}
static void text(int x,int y,const char *s,int color){for(;*s;++s,x+=8)for(int cy=0;cy<8;++cy)for(int cx=0;cx<8;++cx)if(font8x8_basic[uint8_t(*s)&127][cy]&(1<<cx))pixel(x+cx,y+cy,color);}
static void draw(int selected,unsigned seconds,bool card){
    memset(wire,0,384*64);
    text(72,8,"GAMES",2);text(72,34,"DOOM",selected==0?3:1);text(72,54,"QUAKE",selected==1?3:1);
    text(72,82,"X PLAY",1);char count[16];snprintf(count,sizeof(count),"DEMO %02u",seconds);text(68,100,count,1);
    text(72,116,sdTransferBusy()?"COPY":card?"USB OK":"NO SD",sdTransferBusy()?3:1);
    uint32_t changed;panel->drawIndexedFrame(wire,384,64,palette,xMap,yMap,nullptr,false,changed);
}
extern "C" void app_main(void) {
    gpio_set_direction(GPIO_NUM_11,GPIO_MODE_OUTPUT);gpio_set_level(GPIO_NUM_11,0);
    setvbuf(stdout,nullptr,_IONBF,0);
    HUB75_I2S_CFG cfg(128,64,3);cfg.gpio={4,5,6,7,15,16,18,8,3,42,9,40,2,41};
    cfg.swap_red_blue_columns=kPortraitSwapRedBlueColumns;
    cfg.i2sspeed=HUB75_I2S_CFG::HZ_10M;cfg.clkphase=false;cfg.double_buff=false;cfg.setPixelColorDepthBits(8);
    panel=new MatrixPanel_I2S_DMA(cfg);if(!panel->begin())abort();panel->setBrightness8(255);
    wire=(uint8_t*)heap_caps_calloc(384*64,1,MALLOC_CAP_SPIRAM);if(!wire)abort();
    for(int x=0;x<384;++x)xMap[x]=x;for(int y=0;y<64;++y)yMap[y]=y;
    palette[1]=panel->color565(96,96,96);palette[2]=0xffff;palette[3]=panel->color565(255,160,20);
    bool card=sdTransferInit();
    uart_config_t uart={};uart.baud_rate=115200;uart.data_bits=UART_DATA_8_BITS;uart.parity=UART_PARITY_DISABLE;uart.stop_bits=UART_STOP_BITS_1;uart.source_clk=UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_1,&uart));ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1,45,46,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1,4096,0,0,nullptr,0));
    usb_serial_jtag_driver_config_t usb=USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();usb.rx_buffer_size=8192;usb.tx_buffer_size=8192;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&usb));
    usb_serial_jtag_vfs_use_driver();
    GamepadLink::Host host;GamepadLink::Parser parser;
    int selected=0,previousDir=0;bool previousSelect=false,controlsArmed=false;
    uint32_t lastActivity=esp_timer_get_time()/1000,lastDraw=0,lastUsbCommand=lastActivity;
    char command[2300];size_t used=0;bool overflow=false;
    printf("ARCADE: launcher ready, SD=%u, default Doom demos after 30 s\n",card);
    while(true){
        uint32_t now=esp_timer_get_time()/1000;
        uint8_t bytes[512];int n=uart_read_bytes(UART_NUM_1,bytes,sizeof(bytes),0);
        for(int i=0;i<n;++i){GamepadLink::Frame f;if(parser.feed(bytes[i],f))host.receive(f,now);}
        GamepadLink::Frame f;if(host.poll(now,f)){uint8_t out[GamepadLink::kMaxWire];size_t size=GamepadLink::encode(f,out,sizeof(out));uart_write_bytes(UART_NUM_1,out,size);}
        auto s=host.input(now);
        bool active=(s.flags&3)==3&&(s.buttons||s.misc||s.dpad||s.l2>=256||s.r2>=256||std::abs(s.lx)>=160||std::abs(s.ly)>=160||std::abs(s.rx)>64||std::abs(s.ry)>128);
        if(active)lastActivity=now;
        if(host.ready(now)&&!active)controlsArmed=true;
        int direction=(s.dpad&1)||s.ly<-160?-1:(s.dpad&2)||s.ly>160?1:0;
        if(controlsArmed&&direction&&direction!=previousDir){selected=1-selected;lastDraw=0;}previousDir=direction;
        bool choose=s.buttons&1;
        if(controlsArmed&&choose&&!previousSelect&&!sdTransferBusy()){
            printf("ARCADE: selecting %s\n",selected?"Quake":"Doom");
            if(!ArcadeBoot::launch(selected?ArcadeBoot::Game::Quake:ArcadeBoot::Game::Doom,false))printf("ARCADE: launch failed\n");
        }
        previousSelect=choose;
        n=usb_serial_jtag_read_bytes(usbBytes,sizeof(usbBytes),0);
        for(int i=0;i<n;++i){char c=usbBytes[i];
            if(c=='\n'){
                if(!overflow&&used){
                    command[used]=0;
                    if(!strncmp(command,"GAME ",5)&&!sdTransferBusy()) {
                        char game[16],mode[16];
                        if(sscanf(command,"GAME %15s %15s",game,mode)==2 &&
                           (!strcmp(game,"doom")||!strcmp(game,"quake")) &&
                           (!strcmp(mode,"play")||!strcmp(mode,"demo"))) {
                            ArcadeBoot::launch(!strcmp(game,"doom")?ArcadeBoot::Game::Doom:ArcadeBoot::Game::Quake,!strcmp(mode,"demo"));
                        } else printf("FILE ERROR game\n");
                    } else sdTransferCommand(command);
                    lastActivity=lastUsbCommand=esp_timer_get_time()/1000;
                }
                used=0;overflow=false;
            }else if(c!='\r'){if(used+1<sizeof(command))command[used++]=c;else overflow=true;}
        }
        now=esp_timer_get_time()/1000;
        if(sdTransferBusy()&&uint32_t(now-lastUsbCommand)>=15000){char abortCommand[]="ABORT";sdTransferCommand(abortCommand);lastActivity=now;}
        if(sdTransferBusy())lastActivity=now;
        uint32_t elapsed=uint32_t(now-lastActivity);
        if(!sdTransferBusy()&&elapsed>=30000){printf("ARCADE: idle -> Doom demos\n");ArcadeBoot::launch(ArcadeBoot::Game::Doom,true);lastActivity=now;}
        if(!lastDraw||uint32_t(now-lastDraw)>=250){lastDraw=now;draw(selected,(30000-std::min<uint32_t>(elapsed,30000)+999)/1000,card);}
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}
