#include <cassert>
#include <cstdio>
#include <idle_demo_timer.h>
int main() {
    IdleDemoTimer t;t.start(100);
    assert(!t.poll(30099,false,false));assert(t.poll(30100,false,false));
    assert(!t.poll(60100,false,false));
    assert(!t.poll(61000,true,false));assert(!t.poll(90999,false,false));
    assert(t.poll(91000,false,false));
    assert(!t.poll(92000,false,true));assert(!t.poll(192000,false,true));
    assert(!t.poll(200000,false,false));assert(t.poll(222000,false,false));
    t.start(UINT32_MAX-9999);assert(!t.poll(19999,false,false));assert(t.poll(20000,false,false));
    t.start(0);assert(!t.poll(30000,true,false));
    ArcadeExitHold h;assert(!h.update(true,10));assert(!h.update(true,2009));assert(h.update(true,2010));
    assert(!h.update(true,5000));assert(!h.update(false,5001));assert(!h.update(true,6000));assert(h.update(true,8000));
    puts("Idle demos: boundary, renewed activity, demo suppression, wrap and exit hold passed");
}
