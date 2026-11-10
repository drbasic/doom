#include "esp_board.h"
#include "esp_touch.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
void boardInit(void) { gpio_set_direction(11,GPIO_MODE_OUTPUT);gpio_set_level(11,0); }
void boardBacklightOn(void) {}
void boardAudioCodecInit(void) {
    i2c_master_bus_config_t buscfg={.i2c_port=I2C_NUM_0,.sda_io_num=47,.scl_io_num=48,.clk_source=I2C_CLK_SRC_DEFAULT,.glitch_ignore_cnt=7,.flags.enable_internal_pullup=1};
    i2c_master_bus_handle_t bus; ESP_ERROR_CHECK(i2c_new_master_bus(&buscfg,&bus));
    i2c_device_config_t devcfg={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=0x18,.scl_speed_hz=400000};
    i2c_master_dev_handle_t dev;ESP_ERROR_CHECK(i2c_master_bus_add_device(bus,&devcfg,&dev));
    const uint8_t reset[]={0x00,0x1f};ESP_ERROR_CHECK(i2c_master_transmit(dev,reset,2,100));vTaskDelay(pdMS_TO_TICKS(20));
    static const uint8_t regs[][2]={{0x00,0x00},{0x00,0x80},{0x01,0x3f},{0x02,0},{0x03,0x10},{0x04,0x10},{0x05,0},{0x06,3},{0x07,0},{0x08,0xff},{0x09,0x0c},{0x0a,0x0c},{0x0d,1},{0x0e,2},{0x12,0},{0x13,0x10},{0x1c,0x6a},{0x37,8},{0x32,0xff}};
    for(unsigned i=0;i<sizeof(regs)/sizeof(regs[0]);++i)ESP_ERROR_CHECK(i2c_master_transmit(dev,regs[i],2,100));
    gpio_set_level(11,1);
}
bool boardWakeButtonPressed(void){return false;}
bool boardHasTouch(void){return false;}
int boardTouchRead(boardTouchPoint_t *p){(void)p;return -1;}
void touchInit(void){}
uint32_t touchGetButtons(void){return 0;}
void touchGetStick(float *x,float *y){*x=*y=0;}
void touchTakeLook(float *x,float *y){*x=*y=0;}
void touchHideOverlay(void){}
bool touchOverlayVisible(void){return false;}
void touchDrawOverlay(uint16_t *p,int y){(void)p;(void)y;}
