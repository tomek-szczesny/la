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

typedef struct {
    double x0, y0, x1, y1;
    double dx, dy, len;
    double ux, uy; /* unit direction (0,0 if zero-length) */
    double v_cut;  /* min(feed/60, v_lim) mm/s */
    double a_lim;  /* axis-limited accel along vector mm/s^2 */
} LineMotion;

LineMotion grbl_line_motion(const GrblSettings *s, const Line *l);

/*
 * Transition time (seconds) for: finish cut A, rapid G0 to start of cut B, start
 * cut B. Includes decel penalty on A and accel penalty on B (Gemini/GRBL model).
 *
 * Lines are given in their executed direction (x0,y0 -> x1,y1 at f mm/min).
 * If prev is NULL, this is the first line in a group: cost is 0 (nominal speed).
 */
double grbl_transition_time(const GrblSettings *s, const Line *prev, const Line *next);
double grbl_transition_time_m(const GrblSettings *s, const LineMotion *prev, const LineMotion *next);
double grbl_transition_time_mg(const GrblSettings *s, const LineMotion *prev, const LineMotion *next,
                               double dxg, double dyg);

#endif
