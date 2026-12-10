#ifndef GRBL_H
#define GRBL_H

#include "line.h"

typedef struct {
    /* Motion/planner settings used by la_opt transition math. */
    double junction_dev; /* $11 junction deviation (mm) */
    double max_rate_x;   /* $110 X max rate (mm/min) */
    double max_rate_y;   /* $111 Y max rate (mm/min) */
    double accel_x;      /* $120 X acceleration (mm/s^2) */
    double accel_y;      /* $121 Y acceleration (mm/s^2) */

    /* Machine settings (also useful for other la_* tools). */
    double max_pwm;      /* $30 max spindle speed / max PWM value (full PWM duty; laser power scale) */
    double x_res;        /* $100 X steps/mm (recognizable points per mm) */
    double y_res;        /* $101 Y steps/mm (recognizable points per mm) */
    double step_size;    /* 1/min(x_res,y_res) mm, derived absolute precision */
    double max_travel_x; /* $130 X max travel (mm) */
    double max_travel_y; /* $131 Y max travel (mm) */
} GrblSettings;

/* Default values from user's laser-cutter GRBL v1.1 snapshot (~/notes/laser_settings_grbl).
 * Machine-specific; end users should provide their own config. */
#define GRBL_SETTINGS_DEFAULT ((GrblSettings){ \
    .junction_dev = 0.010,   /* $11 */ \
    .max_rate_x   = 10000.0, /* $110 */ \
    .max_rate_y   = 10000.0, /* $111 */ \
    .accel_x      = 500.0,   /* $120 */ \
    .accel_y      = 500.0,   /* $121 */ \
    .max_pwm      = 1000.0,  /* $30 */ \
    .x_res        = 80.0,    /* $100 */ \
    .y_res        = 80.0,    /* $101 */ \
    .step_size    = 0.0125,  /* 1/min(x_res,y_res) */ \
    .max_travel_x = 400.0,   /* $130 */ \
    .max_travel_y = 415.0    /* $131 */ \
})

/* Load settings from a GRBL $$-style file. Returns 0 on success (file read),
 * -1 if file could not be opened. Invalid/unrecognized lines are ignored. */
int grbl_settings_load_file(GrblSettings *s, const char *path);

/* Initialize defaults, then overlay from ~/.config/la-tools/grbl_settings or
 * /etc/la-tools/grbl_settings (first found). Missing files fall back to defaults. */
void grbl_load_settings(GrblSettings *s);

/* Cached settings (lazy-loaded once on first call). */
const GrblSettings *grbl_get_settings(void);

static inline double grbl_step_size(void) {
    return grbl_get_settings()->step_size;
}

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
