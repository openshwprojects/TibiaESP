#include "fluids.h"

uint8_t fluid_wire_color(uint8_t logical_type)
{
    static const uint8_t colors[13] = {
        0, 1, 7, 3, 3, 2, 4, 3, 5, 6, 7, 2, 5
    };
    return logical_type < sizeof(colors) ? colors[logical_type] : 0;
}
