#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <cerrno>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "mbedtls/sha256.h"
#include "sd_transfer.h"

static FILE *upload;
static char target[192],temporary[208],expectedHash[65];
static size_t expected,written,lastOffset,lastSize;
static unsigned char lastData[1024];
static bool mounted;
static int nibble(char c) { if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1; }
static int unhex(const char *s,unsigned char *out,size_t max) {
    size_t n=strlen(s);if(n%2 || n/2>max)return -1;
    for(size_t i=0;i<n/2;++i){int a=nibble(s[2*i]),b=nibble(s[2*i+1]);if(a<0||b<0)return -1;out[i]=(a<<4)|b;}
    return n/2;
}
static void abortUpload() { if(upload)fclose(upload);upload=nullptr;if(temporary[0])unlink(temporary);temporary[0]=0; }
static bool pathFor(const char *hex,char *out,size_t max) {
    unsigned char raw[128];int n=unhex(hex,raw,sizeof(raw)-1);if(n<=0)return false;raw[n]=0;
    if(raw[0]=='/' || memchr(raw,0,n) || strchr((char*)raw,'\\'))return false;
    for(int i=0;i<n;++i)if(raw[i]<32 || raw[i]==127)return false;
    char copy[128];strcpy(copy,(char*)raw);char *save;
    for(char *p=strtok_r(copy,"/",&save);p;p=strtok_r(nullptr,"/",&save))if(!strcmp(p,".")||!strcmp(p,".."))return false;
    return snprintf(out,max,"/sd/%s",raw)<int(max);
}
static bool shaFile(const char *path,char *hex) {
    FILE *f=fopen(path,"rb");if(!f)return false;
    mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);mbedtls_sha256_starts(&ctx,0);
    unsigned char block[4096],hash[32];size_t n;
    while((n=fread(block,1,sizeof(block),f)))mbedtls_sha256_update(&ctx,block,n);
    bool ok=!ferror(f);fclose(f);mbedtls_sha256_finish(&ctx,hash);mbedtls_sha256_free(&ctx);
    for(unsigned i=0;i<32;++i)sprintf(hex+2*i,"%02x",hash[i]);hex[64]=0;return ok;
}
bool sdTransferInit() {
    spi_bus_config_t bus={};bus.mosi_io_num=44;bus.miso_io_num=17;bus.sclk_io_num=1;
    bus.quadwp_io_num=bus.quadhd_io_num=-1;bus.max_transfer_sz=8192;
    if(spi_bus_initialize(SPI2_HOST,&bus,SDSPI_DEFAULT_DMA)!=ESP_OK)return false;
    sdmmc_host_t host=SDSPI_HOST_DEFAULT();host.slot=SPI2_HOST;host.max_freq_khz=20000;
    sdspi_device_config_t slot=SDSPI_DEVICE_CONFIG_DEFAULT();slot.gpio_cs=GPIO_NUM_14;slot.host_id=SPI2_HOST;
    esp_vfs_fat_sdmmc_mount_config_t cfg={};cfg.max_files=5;cfg.allocation_unit_size=16384;cfg.format_if_mount_failed=false;
    sdmmc_card_t *card;mounted=esp_vfs_fat_sdspi_mount("/sd",&host,&slot,&cfg,&card)==ESP_OK;
    return mounted;
}
bool sdTransferBusy(){return upload!=nullptr;}
void sdTransferCommand(char *line) {
    char *save=nullptr,*cmd=strtok_r(line," ",&save);if(!cmd)return;
    if(!strcmp(cmd,"PING")){printf("FILE PONG 1\n");return;}
    if(!mounted){printf("FILE ERROR no_card\n");return;}
    if(!strcmp(cmd,"ABORT")){abortUpload();printf("FILE OK aborted\n");return;}
    if(!strcmp(cmd,"HASH")) {
        char *name=strtok_r(nullptr," ",&save),path[192],hash[65];struct stat st;
        if(!name||!pathFor(name,path,sizeof(path))||stat(path,&st)||!shaFile(path,hash)){printf("FILE ERROR hash_file\n");return;}
        printf("FILE SHA %lu %s\n",(unsigned long)st.st_size,hash);return;
    }
    if(!strcmp(cmd,"LIST")){
        DIR *d=opendir("/sd");if(!d){printf("FILE ERROR directory\n");return;}
        dirent *e;while((e=readdir(d))){char p[512];snprintf(p,sizeof(p),"/sd/%s",e->d_name);struct stat st;
            if(stat(p,&st))continue;printf("FILE ITEM %lu ",(unsigned long)st.st_size);
            for(const unsigned char *c=(const unsigned char*)e->d_name;*c;++c)printf("%02x",*c);printf("\n");}
        closedir(d);printf("FILE OK list\n");return;
    }
    if(!strcmp(cmd,"BEGIN")) {
        char *name=strtok_r(nullptr," ",&save),*size=strtok_r(nullptr," ",&save),*hash=strtok_r(nullptr," ",&save);
        if(!name||!size||!hash||strlen(hash)!=64||!pathFor(name,target,sizeof(target))){printf("FILE ERROR begin\n");return;}
        char *end;unsigned long count=strtoul(size,&end,10);if(*end||count>0x7fffffff){printf("FILE ERROR size\n");return;}
        for(unsigned i=0;i<64;++i)if(nibble(hash[i])<0){printf("FILE ERROR hash\n");return;}
        struct stat destinationStat;
        if(!stat(target,&destinationStat) && !S_ISREG(destinationStat.st_mode)){printf("FILE ERROR not_file\n");return;}
        abortUpload();
        char dirs[192];strcpy(dirs,target);for(char *c=dirs+4;*c;++c)if(*c=='/'){*c=0;if(mkdir(dirs,0777)&&errno!=EEXIST){printf("FILE ERROR mkdir\n");return;}*c='/';}
        snprintf(temporary,sizeof(temporary),"%s.upload",target);upload=fopen(temporary,"wb");
        if(!upload){temporary[0]=0;printf("FILE ERROR open\n");return;}
        expected=count;written=0;lastSize=0;strcpy(expectedHash,hash);for(char *c=expectedHash;*c;++c)*c=tolower(*c);
        printf("FILE READY 0\n");return;
    }
    if(!strcmp(cmd,"DATA")) {
        char *offset=strtok_r(nullptr," ",&save),*hex=strtok_r(nullptr," ",&save);unsigned char bytes[1024];
        if(!upload||!offset||!hex){printf("FILE ERROR state\n");return;}
        char *end;unsigned long pos=strtoul(offset,&end,10);int n=unhex(hex,bytes,sizeof(bytes));
        if(*end||n<=0){printf("FILE ERROR data\n");return;}
        if(pos==lastOffset&&lastSize==size_t(n)&&!memcmp(bytes,lastData,n)){printf("FILE ACK %lu\n",(unsigned long)written);return;}
        if(pos!=written||size_t(n)>expected-written){printf("FILE ERROR offset\n");return;}
        if(fwrite(bytes,1,n,upload)!=size_t(n)){abortUpload();printf("FILE ERROR write\n");return;}
        lastOffset=pos;lastSize=n;memcpy(lastData,bytes,n);written+=n;printf("FILE ACK %lu\n",(unsigned long)written);return;
    }
    if(!strcmp(cmd,"END")) {
        if(!upload||written!=expected){printf("FILE ERROR incomplete\n");return;}
        bool ok=fflush(upload)==0 && fsync(fileno(upload))==0;
        fclose(upload);upload=nullptr;char hash[65];
        if(!ok||!shaFile(temporary,hash)||strcmp(hash,expectedHash)){abortUpload();printf("FILE ERROR checksum\n");return;}
        char previous[208];snprintf(previous,sizeof(previous),"%s.previous",target);
        struct stat st;bool existed=stat(target,&st)==0;
        if(existed){struct stat oldBackup;if(!stat(previous,&oldBackup)){abortUpload();printf("FILE ERROR backup_exists\n");return;}if(rename(target,previous)){abortUpload();printf("FILE ERROR backup\n");return;}}
        if(rename(temporary,target)){if(existed)rename(previous,target);abortUpload();printf("FILE ERROR rename\n");return;}
        temporary[0]=0;if(existed)unlink(previous);printf("FILE DONE %lu %s\n",(unsigned long)written,hash);return;
    }
    printf("FILE ERROR command\n");
}
