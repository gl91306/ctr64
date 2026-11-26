#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Optional hand-edited controls.txt, then controls/<ROM id>.advanced.txt. */
void control_map_load(const char *rom_id);
bool control_map_active(void);
/* Apply configured output directions to the normal controller state. */
int16_t control_map_state(unsigned device, unsigned index, unsigned id, int16_t normal,
                          uint32_t held, int circle_x, int circle_y,
                          int cstick_x, int cstick_y, int range);
bool control_map_z(uint32_t held, bool normal);
