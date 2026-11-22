#include <assert.h>
#include <stdio.h>
#include "volume_control.h"

int main() {
    VolumeControl v;
    assert(v.level() == 1);
    assert(v.update(1, true, 0) && v.level() == 2);
    assert(!v.update(1, true, 399));
    assert(v.update(1, true, 400) && v.level() == 3);
    assert(!v.update(1, true, 499));
    assert(v.update(1, true, 500) && v.level() == 4);
    assert(!v.update(0, true, 501));
    assert(v.update(2, true, 502) && v.level() == 3);
    assert(!v.update(3, true, 503)); // Opposite directions cancel.
    assert(!v.update(1, false, 504)); // Menu navigation never changes volume.
    assert(!v.update(1, true, 505)); // A held menu key does not leak into gameplay.
    assert(!v.update(0, true, 506));
    assert(v.update(1, true, 507) && v.level() == 4);
    for (uint32_t now = 1000; now < 10000; now += 100) v.update(1, true, now);
    assert(v.level() == 20);
    assert(!v.update(1, true, 10100));
    v.update(0, true, 10101);
    for (uint32_t now = 10200; now < 20000; now += 100) v.update(2, true, now);
    assert(v.level() == 0);
    assert(!v.update(2, true, 20100));
    assert(VolumeControl::gainQ15(0) == 0);
    assert(VolumeControl::gainQ15(1) >= 32 && VolumeControl::gainQ15(1) <= 34);
    assert(VolumeControl::gainQ15(kDefaultAudioVolume) == kDefaultAudioGainQ15);
    assert(VolumeControl::gainQ15(20) == 32767);
    assert(VolumeControl::gainQ15(100) == 32767);
    for (unsigned level = 1; level <= 20; ++level)
        assert(VolumeControl::gainQ15(level) > VolumeControl::gainQ15(level - 1));
    VolumeControl wrap;
    wrap.update(1, true, 0xfffffff0u);
    assert(!wrap.update(1, true, 383));
    assert(wrap.update(1, true, 384) && wrap.level() == 3);
    puts("Volume: press/hold repeat, menu isolation, mute/maximum, gain and clock wrap passed");
}
