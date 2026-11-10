#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "matrix_hooks.h"
static uint32_t length;
static int sdFile = -1;
static int openSdPak(void) {
    // Waveshare schematic: SD_CLK=1, SD_MOSI=44, SD_MISO=17, SD_CS=14.
    spi_bus_config_t bus={.mosi_io_num=44,.miso_io_num=17,.sclk_io_num=1,.quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=8192};
    if (spi_bus_initialize(SPI2_HOST,&bus,SDSPI_DEFAULT_DMA)!=ESP_OK) return 0;
    sdmmc_host_t host=SDSPI_HOST_DEFAULT();host.slot=SPI2_HOST;host.max_freq_khz=20000;
    sdspi_device_config_t slot=SDSPI_DEVICE_CONFIG_DEFAULT();slot.gpio_cs=14;slot.host_id=SPI2_HOST;
    esp_vfs_fat_sdmmc_mount_config_t mount={.format_if_mount_failed=false,.max_files=4,.allocation_unit_size=16384};
    sdmmc_card_t *card;
    if (esp_vfs_fat_sdspi_mount("/sd",&host,&slot,&mount,&card)!=ESP_OK) {spi_bus_free(SPI2_HOST);return 0;}
    struct stat st;
    sdFile=open("/sd/PAK0.PAK",O_RDONLY);
    if (sdFile<0 || fstat(sdFile,&st)!=0 || st.st_size<12 || st.st_size>0x7fffffff) {
        if(sdFile>=0)close(sdFile);sdFile=-1;return 0;
    }
    char magic[4];
    if(pread(sdFile,magic,4,0)!=4 || memcmp(magic,"PACK",4)) {close(sdFile);sdFile=-1;return 0;}
    length=st.st_size;printf("QUAKE PAK: microSD, %lu bytes\n",(unsigned long)length);return 1;
}
uint32_t matrixPakSize(void) {
    if (openSdPak()) return length;
    printf("QUAKE PAK: insert FAT32 microSD with converted PAK0.PAK\n");
    return 0;
}

int matrixPakRead(uint32_t offset,void *data,size_t size) {
    if(offset>length || size>length-offset) return 0;
    if(sdFile<0) return 0;
    return (int)pread(sdFile,data,size,offset);
}
