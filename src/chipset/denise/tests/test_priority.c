#include <stdio.h>
#include <assert.h>
#include <string.h>

#include "denise/render/priority.h"

int main(void)
{
    uint8_t sprite_px[8];
    priority_result_t r;

    /* --- all sprites transparent, playfield opaque → playfield wins --- */
    memset(sprite_px, 0, sizeof(sprite_px));
    r = denise_priority_resolve(5, false, sprite_px, 0x0000u);
    assert(!r.from_sprite);
    assert(r.color_index == 5);

    /* --- all transparent (both PF and sprites) → background (0) --- */
    r = denise_priority_resolve(0, false, sprite_px, 0x0000u);
    assert(!r.from_sprite);
    assert(r.color_index == 0);

    /* --- sprite 0 opaque, playfield transparent → sprite 0 wins --- */
    sprite_px[0] = 17;
    r = denise_priority_resolve(0, false, sprite_px, 0x0000u);
    assert(r.from_sprite);
    assert(r.sprite_num  == 0);
    assert(r.color_index == 17);

    /* --- HRM table 7-2: a playfield stands behind as many pairs as its bits say --- */
    for (unsigned value = 0; value <= 4; value++) {
        for (unsigned sprite = 0; sprite < 8; sprite++) {
            bool before = sprite / 2u < value;
            memset(sprite_px, 0, sizeof(sprite_px));
            sprite_px[sprite] = 20;
            r = denise_priority_resolve(5, false, sprite_px, (uint16_t)value);
            assert(r.from_sprite == before);
            assert(r.color_index == (before ? 20 : 5));
            r = denise_priority_resolve(9, true, sprite_px, (uint16_t)(value << 3));
            assert(r.from_sprite == before);
            assert(r.color_index == (before ? 20 : 9));
        }
    }

    /* --- sprite 0 and sprite 7 both opaque → sprite 0 wins (lower number) --- */
    memset(sprite_px, 0, sizeof(sprite_px));
    sprite_px[0] = 17;
    sprite_px[7] = 31;
    r = denise_priority_resolve(0, false, sprite_px, 0x0000u);
    assert(r.from_sprite);
    assert(r.sprite_num  == 0);
    assert(r.color_index == 17);

    printf("test_priority: PASS\n");
    return 0;
}
