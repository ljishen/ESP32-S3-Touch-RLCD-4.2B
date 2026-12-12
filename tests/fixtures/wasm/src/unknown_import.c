/* Imports a function this system does not have. */
#include "rlcd.h"

RLCD_IMPORT("rlcd_ui_v1", "draw_pixels") void draw_pixels(int x, int y);

RLCD_EXPORT("rlcd_build") void rlcd_build(int screen) { draw_pixels(screen, 0); }
RLCD_EXPORT("rlcd_event") void rlcd_event(int screen, int id, int value) { (void)screen, (void)id, (void)value; }
