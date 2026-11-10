#include "audio_resampler.h"
#include <cassert>
#include <cmath>
#include <cstdio>

int main(int argc, char **argv) {
    QuakeResampler r;
    quakeResamplerInit(&r);
    int16_t input[2]={15000,-7000}, out[8];
    for(int i=0;i<100;++i) quakeResampleFrame(&r,input,32768,out);
    for(int p=0;p<4;++p) { assert(out[p*2]==15000); assert(out[p*2+1]==-7000); }
    quakeResampleFrame(&r,input,0,out);
    for(auto value:out) assert(value==0);
    quakeResamplerInit(&r);
    for(int i=0;i<300;++i) {
        input[0]=(i&1)?32767:-32768;input[1]=0;
        quakeResampleFrame(&r,input,32768,out);
        for(int p=0;p<4;++p) assert(out[p*2+1]==0);
    }
    if(argc>1) {
        FILE *file=fopen(argv[1],"wb"); assert(file);
        quakeResamplerInit(&r);
        for(int i=0;i<8192;++i) {
            input[0]=std::lround(12000*std::sin(2*3.141592653589793*371*i/4096));input[1]=0;
            quakeResampleFrame(&r,input,32768,out);
            if(i>=4096) for(int p=0;p<4;++p) fwrite(&out[p*2],sizeof(int16_t),1,file);
        }
        fclose(file);
    }
    puts("Quake resampler: DC level, stereo isolation, mute and full-scale input passed");
}
