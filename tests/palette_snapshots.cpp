// Shared tables retain their pixels when the producer changes selection.
#include <cassert>
#include <cstdint>
#include <cstring>
#include "palette_esp32.h"

int main() {
    uint8_t raw[14][768];
    for (unsigned p=0;p<14;++p)
        for (unsigned i=0;i<768;++i) raw[p][i]=uint8_t(i+p*17);
    assert(!DG_PaletteInit(raw,0));
    assert(DG_PaletteInit(raw,14));
    const uint32_t* queued[14];
    uint32_t expected[14][256];
    for (unsigned p=0;p<14;++p) {
        DG_PaletteLoad(raw[p]);
        assert(DG_PaletteIndex()==p);
        queued[p]=DG_PaletteRGB(p);
        for (unsigned i=0;i<256;++i) {
            expected[p][i]=uint32_t(raw[p][3*i])<<16 | uint32_t(raw[p][3*i+1])<<8 | raw[p][3*i+2];
            assert(DG_PaletteColor888(i)==expected[p][i]);
        }
    }
    for (unsigned round=0;round<50;++round) {
        DG_PaletteLoad(raw[round%14]);
        for (unsigned p=0;p<14;++p) assert(!memcmp(queued[p],expected[p],sizeof(expected[p])));
    }
    uint8_t copy[768];memcpy(copy,raw[4],768);
    DG_PaletteLoad(copy);
    assert(DG_PaletteIndex()==4);
    assert(!DG_PaletteRGB(14));
}
