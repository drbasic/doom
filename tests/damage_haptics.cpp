#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "damage_haptics.h"

static DamagePulse hit(int damage, uint32_t angle, bool directional = true) {
    DamageHaptics h;
    h.hit(damage, angle, directional);
    return h.poll(1000);
}

int main() {
    const auto front = hit(10, 0);
    assert(front.send && front.newHit && front.damage == 10);
    assert(front.durationMs == 160 && front.weak == 96 && front.strong == 96);
    const auto left = hit(10, 0x40000000u);
    assert(left.strong == 96 && left.weak == 0);
    const auto right = hit(10, 0xc0000000u);
    assert(right.weak == 96 && right.strong == 0);
    const auto diagonal = hit(10, 0x20000000u);
    assert(diagonal.strong == 96 && diagonal.weak == 48);
    const auto environment = hit(10, 0xc0000000u, false);
    assert(environment.weak == 96 && environment.strong == 96);
    assert(!hit(0, 0).send && !hit(-10, 0).send);
    for (int damage = 1; damage < 100; ++damage) {
        const auto a = hit(damage, 0), b = hit(damage + 1, 0);
        assert(b.durationMs >= a.durationMs && b.weak >= a.weak && b.strong >= a.strong);
        assert(a.durationMs <= 460 && a.weak <= 255 && a.strong <= 255);
    }
    assert(hit(INT_MAX, 0).damage == 1000);
    assert(hit(INT_MAX, 0).durationMs == 460);

    DamageHaptics rear;
    rear.hit(10, 0x80000000u, true);
    const auto first = rear.poll(1000);
    assert(first.durationMs == 80 && rear.active(1081)); // Active throughout the quiet gap.
    assert(!rear.poll(1139).send);
    const auto second = rear.poll(1140);
    assert(second.send && !second.newHit && second.durationMs == 80);
    assert(second.weak == first.weak && second.strong == first.strong);
    assert(!rear.poll(1141).send && !rear.active(1220));

    DamageHaptics late;
    late.hit(10, 0x80000000u, true); late.poll(0);
    assert(late.poll(150).durationMs == 70); // A delayed frame gets only the remaining time.
    late.hit(10, 0x80000000u, true); late.poll(1000);
    assert(!late.poll(2000).send); // Never replay an expired second pulse.
    late.hit(10, 0x80000000u, true); late.poll(3000);
    late.clear();
    assert(!late.active(3010) && !late.poll(3200).send);

    DamageHaptics combined;
    combined.hit(10, 0x40000000u, true);
    combined.hit(10, 0xc0000000u, true);
    const auto both = combined.poll(0);
    assert(both.damage == 20 && both.weak == both.strong && both.weak == 136);
    combined.hit(INT_MAX, 0x40000000u, true);
    combined.hit(INT_MAX, 0xc0000000u, true);
    assert(combined.poll(1000).damage == 1000);

    DamageHaptics replace;
    replace.hit(10, 0x80000000u, true); replace.poll(0);
    replace.hit(5, 0x40000000u, true);
    assert(replace.poll(100).newHit);
    assert(!replace.poll(140).send); // Old rear follow-up was replaced by the new hit.
    DamageHaptics wrap;
    wrap.hit(10, 0x80000000u, true); wrap.poll(0xfffffff0u);
    assert(!wrap.poll(123).send);
    assert(wrap.poll(124).send);
    wrap.poll(1000);
    assert(!wrap.active(0xfffffff0u)); // Completed effects do not reappear on a later wrap.
    PickupHaptics pickup;
    pickup.pickedUp(); pickup.pickedUp();
    assert(pickup.poll(0, true)); // Several simultaneous items produce one soft pulse.
    assert(!pickup.poll(1, true));
    pickup.pickedUp();
    assert(!pickup.poll(119, true));
    assert(!pickup.poll(120, true)); // No delayed replay of the throttled item.
    pickup.pickedUp();
    assert(pickup.poll(120, true));
    pickup.pickedUp();
    assert(!pickup.poll(300, false)); // Damage has priority, including the rear quiet gap.
    assert(!pickup.poll(500, true));
    pickup.pickedUp(); pickup.clear();
    assert(!pickup.poll(600, true));
    pickup.pickedUp();
    assert(pickup.poll(0xfffffff0u, true));
    pickup.pickedUp();
    assert(!pickup.poll(100, true));
    pickup.pickedUp();
    assert(pickup.poll(104, true));
    puts("Damage haptics: direction, damage scaling, aggregation, rear pulses, cancellation and clock wrap passed");
}
