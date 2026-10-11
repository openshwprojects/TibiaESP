/* Tibia 7.7 stores logical fluid types but transmits one of eight colors. */
#ifndef TIBIAESP_FLUIDS_H
#define TIBIAESP_FLUIDS_H

#include <stdint.h>

uint8_t fluid_wire_color(uint8_t logical_type);

#endif /* TIBIAESP_FLUIDS_H */
