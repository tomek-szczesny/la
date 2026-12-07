#ifndef GRBL_H
#define GRBL_H

#include "line.h"

typedef struct {
    double junction_dev; /* $11 (mm) */
    double max_rate_x;   /* $110 (mm/min) */
    double max_rate_y;   /* $111 (mm/min) */
    double accel_x;      /* $120 (mm/s^2) */
    double accel_y;      /* $121 (mm/s^2) */
} GrblSettings;

GrblSettings grbl_defaults(void);

/*
 * Transition time (seconds) for: finish cut A, rapid G0 to start of cut B, start
 * cut B. Includes decel penalty on A and accel penalty on B (Gemini/GRBL model).
 *
 * Lines are given in their executed direction (x0,y0 -> x1,y1 at f mm/min).
 * If prev is NULL, this is the first line in a group: cost is 0 (nominal speed).
 */
double grbl_transition_time(const GrblSettings *s, const Line *prev, const Line *next);

#endif
