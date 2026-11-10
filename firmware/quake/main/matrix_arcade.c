#include <stdio.h>
#include <string.h>
#include "quakedef.h"
#include "matrix_hooks.h"
void M_Menu_Main_f(void);
int matrixBootWantsDemo(void);
void matrixIdleStarted(void);

int matrixDemoShowing(void) {
    return _g->cls.demoplayback && key_dest == key_game && !_g->cl.paused;
}
int matrixDemoStuffText(const char *text) {
    if (!_g->cls.demoplayback || _g->cls.demonum < 0) return 0;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
    const char *command = "map qd1qmenu";
    size_t n = strlen(command);
    if (strncmp(text, command, n)) return 0;
    text += n;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
    if (*text) return 0;
    printf("ARCADE: skipped Qd100Q menu map; continuing demo playlist\n");
    return 1;
}
void matrixStartDemos(void) {
    CL_Disconnect();
    if (sv.active) Host_ShutdownServer(false);
    memset(_g->cls.demos,0,sizeof(_g->cls.demos));
    FILE *f=fopen("/sd/QDEMO.TXT","r");
    unsigned count=0;char line[64];
    while(f && count<MAX_DEMOS && fgets(line,sizeof(line),f)) {
        line[strcspn(line,"\r\n")]=0;
        size_t n=strlen(line);
        if(!n || line[0]=='#') continue;
        if(n>=MAX_DEMONAME || strspn(line,"abcdefghijklmnopqrstuvwxyz0123456789_")!=n) continue;
        memcpy(_g->cls.demos[count++],line,n+1);
    }
    if(f)fclose(f);
    if(!count) {
        strcpy(_g->cls.demos[0],"demo1");strcpy(_g->cls.demos[1],"demo2");strcpy(_g->cls.demos[2],"demo3");count=3;
    }
    key_dest=key_game;
    _g->cls.demonum=0;
    CL_NextDemo();
    printf("ARCADE: Quake demo playlist, %u recordings\n",count);
}
void matrixGameStarted(void) {
    // Finish the original quake.rc before applying the chosen launch mode.
    Cbuf_Execute();
    if(matrixBootWantsDemo()) matrixStartDemos();
    else {
        CL_Disconnect();_g->cls.demonum=-1;M_Menu_Main_f();
        printf("ARCADE: Quake ready, idle timeout 30 s\n");
    }
    matrixIdleStarted();
}
