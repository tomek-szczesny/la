#include "grbl.h"

#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static inline double min_d(double a, double b) { return (a < b) ? a : b; }
static inline double max_d(double a, double b) { return (a > b) ? a : b; }

static void grbl_settings_recompute(GrblSettings *s) {
    double rx = s->x_res;
    double ry = s->y_res;
    double m = 0.0;
    if (rx > 0.0) m = rx;
    if (ry > 0.0 && (m <= 0.0 || ry < m)) m = ry;
    if (m > 0.0) s->step_size = 1.0 / m;
}

static int grbl_parse_setting_line(const char *line, int *key_out, double *val_out) {
    const char *p = line;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '$') return 0;
    p++;
    if (!isdigit((unsigned char)*p)) return 0;
    errno = 0;
    char *end = NULL;
    long key = strtol(p, &end, 10);
    if (errno != 0 || end == p) return 0;
    p = end;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0' || *p == '\r' || *p == '\n') return 0;
    errno = 0;
    end = NULL;
    double val = strtod(p, &end);
    if (end == p) return 0;
    /* Allow trailing whitespace / CR / LF / other junk (UART artifacts, comments). */
    (void)errno;
    *key_out = (int)key;
    *val_out = val;
    return 1;
}

static void grbl_settings_apply(GrblSettings *s, int key, double val) {
    switch (key) {
    case 11:  if (val > 0.0) s->junction_dev = val; break;
    case 30:  if (val > 0.0) s->max_pwm = val; break;
    case 100: if (val > 0.0) s->x_res = val; break;
    case 101: if (val > 0.0) s->y_res = val; break;
    case 110: if (val > 0.0) s->max_rate_x = val; break;
    case 111: if (val > 0.0) s->max_rate_y = val; break;
    case 120: if (val > 0.0) s->accel_x = val; break;
    case 121: if (val > 0.0) s->accel_y = val; break;
    case 130: if (val > 0.0) s->max_travel_x = val; break;
    case 131: if (val > 0.0) s->max_travel_y = val; break;
    default: break; /* unknown key: ignore */
    }
}

int grbl_settings_load_file(GrblSettings *s, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        int key = 0;
        double val = 0.0;
        if (grbl_parse_setting_line(line, &key, &val)) {
            grbl_settings_apply(s, key, val);
        }
        /* else ignore invalid/unrecognized line */
    }
    fclose(f);
    grbl_settings_recompute(s);
    return 0;
}

void grbl_load_settings(GrblSettings *s) {
    *s = GRBL_SETTINGS_DEFAULT;

    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        char path[PATH_MAX];
        int n = snprintf(path, sizeof(path), "%s/.config/la-tools/grbl_settings", home);
        if (n > 0 && (size_t)n < sizeof(path)) {
            if (grbl_settings_load_file(s, path) == 0) return;
        }
    }

    (void)grbl_settings_load_file(s, "/etc/la-tools/grbl_settings");
}

const GrblSettings *grbl_get_settings(void) {
    static int loaded = 0;
    static GrblSettings cached;
    if (!loaded) {
        grbl_load_settings(&cached);
        loaded = 1;
    }
    return &cached;
}

/* Compute axis-limited max velocity (mm/s) and acceleration (mm/s^2) along a vector. */
static void get_vector_limits(const GrblSettings *s, double dx, double dy, double len,
                              double *v_lim, double *a_lim) {
    double vx_max = s->max_rate_x / 60.0;
    double vy_max = s->max_rate_y / 60.0;
    double ax = fabs(dx);
    double ay = fabs(dy);

    double vx = (ax > 1e-12) ? (vx_max * len / ax) : DBL_MAX;
    double vy = (ay > 1e-12) ? (vy_max * len / ay) : DBL_MAX;
    *v_lim = min_d(vx, vy);

    double acc_x = (ax > 1e-12) ? (s->accel_x * len / ax) : DBL_MAX;
    double acc_y = (ay > 1e-12) ? (s->accel_y * len / ay) : DBL_MAX;
    *a_lim = min_d(acc_x, acc_y);
}

/* Exact GRBL junction speed (mm/s) between two unit direction vectors. */
static double calc_junction_speed(const GrblSettings *s,
                                  double ux1, double uy1, double ux2, double uy2,
                                  double v_max1, double v_max2) {
    double v_cap = min_d(v_max1, v_max2);
    double cos_theta = -(ux1 * ux2 + uy1 * uy2); /* Interior angle cosine */

    if (cos_theta <= -0.9999999) {
        return v_cap; /* Straight ahead (0 deg deflection) */
    }
    if (cos_theta >= 0.9999999) {
        return 0.0;   /* Complete 180 deg U-turn */
    }

    /* Conservative early cap: v_junc grows with a_junc. If even the minimum
     * axis acceleration would produce v_junc >= v_cap, skip the full sqrt path.
     * v_junc = sqrt(a * jd * s / (1-s)), s = sin(theta/2) = sqrt((1-cos_theta)/2).
     * v_junc >= v_cap  <=>  s >= R/(1+R), R = v_cap^2/(a*jd)
     *                  <=>  (1-cos_theta) >= 2*t^2, t = R/(1+R). */
    double a_min = min_d(s->accel_x, s->accel_y);
    double jd = s->junction_dev;
    if (a_min > 0.0 && jd > 0.0) {
        double R = (v_cap * v_cap) / (a_min * jd);
        double t = R / (1.0 + R);
        if ((1.0 - cos_theta) >= 2.0 * t * t) return v_cap;
    }

    /* Bisector direction pointing toward inside of turn (normalization not needed). */
    double bx = fabs(ux2 - ux1);
    double by = fabs(uy2 - uy1);
    double b_len2 = bx * bx + by * by;
    if (b_len2 < 1e-24) return v_cap;
    double b_len = sqrt(b_len2);

    double ax_lim = (bx > 1e-12) ? (s->accel_x * b_len / bx) : DBL_MAX;
    double ay_lim = (by > 1e-12) ? (s->accel_y * b_len / by) : DBL_MAX;
    double a_junc = min_d(ax_lim, ay_lim);

    /* sin(theta / 2) = sqrt((1 - cos_theta) / 2) */
    double sin_half_theta = sqrt(0.5 * (1.0 - cos_theta));
    double denom = (1.0 - sin_half_theta);
    if (denom <= 1e-12) return 0.0;
    double v_junc = sqrt((a_junc * jd * sin_half_theta) / denom);

    return min_d(v_junc, v_cap);
}

/* Time (seconds) to traverse distance L with entry speed v0, exit speed v1, limits v_max, a_max. */
static double segment_time(double L, double v0, double v1, double v_max, double a_max) {
    if (L <= 1e-12) return 0.0;
    if (a_max <= 1e-12) {
        double v = min_d(v_max, min_d(v0, v1));
        return (v > 1e-12) ? (L / v) : 0.0;
    }

    /* Clamp entry/exit speeds to what is physically reachable over distance L */
    v0 = min_d(v0, v_max);
    v1 = min_d(v1, v_max);
    if (v0 * v0 > v1 * v1 + 2.0 * a_max * L) v0 = sqrt(v1 * v1 + 2.0 * a_max * L);
    if (v1 * v1 > v0 * v0 + 2.0 * a_max * L) v1 = sqrt(v0 * v0 + 2.0 * a_max * L);

    double d_accel = (v_max * v_max - v0 * v0) / (2.0 * a_max);
    double d_decel = (v_max * v_max - v1 * v1) / (2.0 * a_max);

    if (d_accel + d_decel <= L) {
        /* Trapezoidal profile: reaches v_max */
        double t_accel  = (v_max - v0) / a_max;
        double t_decel  = (v_max - v1) / a_max;
        double t_cruise = (L - d_accel - d_decel) / v_max;
        return t_accel + t_cruise + t_decel;
    } else {
        /* Triangular profile: peaks below v_max */
        double v_peak = sqrt(max_d(0.0, a_max * L + 0.5 * (v0 * v0 + v1 * v1)));
        return ((v_peak - v0) + (v_peak - v1)) / a_max;
    }
}

/* Extra time wasted (seconds) changing speed between v_start and v_end over segment length L. */
static double ramp_penalty_time(double L, double v_start, double v_end, double v_cruise, double a_max) {
    if (L <= 1e-12 || fabs(v_start - v_end) <= 1e-9) return 0.0;
    if (a_max <= 1e-12 || v_cruise <= 1e-12) return 0.0;

    double v_hi = max_d(v_start, v_end);
    double v_lo = min_d(v_start, v_end);
    v_hi = min_d(v_hi, v_cruise);

    double d_ramp = (v_hi * v_hi - v_lo * v_lo) / (2.0 * a_max);
    if (d_ramp > L) {
        /* Segment is shorter than full ramp distance; solve for actual speed change over L */
        d_ramp = L;
        v_lo = sqrt(max_d(0.0, v_hi * v_hi - 2.0 * a_max * L));
    }

    double t_actual = (v_hi - v_lo) / a_max;
    double t_ideal  = d_ramp / v_cruise; /* Time the same distance would take at full cruise speed */
    return max_d(0.0, t_actual - t_ideal);
}

LineMotion grbl_line_motion(const GrblSettings *s, const Line *l) {
    LineMotion m;
    m.x0 = (double)l->x0; m.y0 = (double)l->y0;
    m.x1 = (double)l->x1; m.y1 = (double)l->y1;
    m.dx = m.x1 - m.x0;
    m.dy = m.y1 - m.y0;
    m.len = sqrt(m.dx * m.dx + m.dy * m.dy);
    if (m.len > 1e-12) {
        m.ux = m.dx / m.len;
        m.uy = m.dy / m.len;
    } else {
        m.ux = 0.0;
        m.uy = 0.0;
    }
    double v_lim = 0.0, a_lim = 0.0;
    get_vector_limits(s, m.dx, m.dy, m.len, &v_lim, &a_lim);
    m.a_lim = a_lim;
    m.v_cut = min_d(fmax(0.0, (double)l->f) / 60.0, v_lim);
    return m;
}

double grbl_transition_time_mg(const GrblSettings *s, const LineMotion *prev, const LineMotion *next,
                               double dxg, double dyg) {
    if (!next) return 0.0;
    /* First line in a group: assume it starts at nominal speed (no transition cost). */
    if (!prev) return 0.0;

    double L1 = prev->len;
    double v_cut1 = prev->v_cut, a1_lim = prev->a_lim;

    /* 2. G0 rapid vector & limits */
    double Lg = sqrt(dxg * dxg + dyg * dyg);
    double vg_max, ag_max;
    get_vector_limits(s, dxg, dyg, Lg, &vg_max, &ag_max);

    double L2 = next->len;
    double v_cut2 = next->v_cut, a2_lim = next->a_lim;

    /* Handle zero-length G0 jump (connected segments) */
    if (Lg <= 1e-12) {
        if (L1 <= 1e-12 || L2 <= 1e-12) return 0.0;
        double v_j = calc_junction_speed(s, prev->ux, prev->uy, next->ux, next->uy, v_cut1, v_cut2);
        return ramp_penalty_time(L1, v_cut1, v_j, v_cut1, a1_lim) +
               ramp_penalty_time(L2, v_j, v_cut2, v_cut2, a2_lim);
    }

    double uxg = dxg / Lg;
    double uyg = dyg / Lg;

    /* Junction 1: End of Cut 1 -> Start of G0 */
    double v_j1 = (L1 > 1e-12)
        ? calc_junction_speed(s, prev->ux, prev->uy, uxg, uyg, v_cut1, vg_max)
        : 0.0;

    /* Junction 2: End of G0 -> Start of Cut 2 */
    double v_j2 = (L2 > 1e-12)
        ? calc_junction_speed(s, uxg, uyg, next->ux, next->uy, vg_max, v_cut2)
        : 0.0;

    /* Sum: Decel penalty on Cut 1 + G0 travel time + Accel penalty on Cut 2 */
    double t_decel_cut1 = ramp_penalty_time(L1, v_cut1, v_j1, v_cut1, a1_lim);
    double t_g0         = segment_time(Lg, v_j1, v_j2, vg_max, ag_max);
    double t_accel_cut2 = ramp_penalty_time(L2, v_j2, v_cut2, v_cut2, a2_lim);

    return t_decel_cut1 + t_g0 + t_accel_cut2;
}

double grbl_transition_time_m(const GrblSettings *s, const LineMotion *prev, const LineMotion *next) {
    if (!next) return 0.0;
    if (!prev) return 0.0;
    double dxg = next->x0 - prev->x1;
    double dyg = next->y0 - prev->y1;
    return grbl_transition_time_mg(s, prev, next, dxg, dyg);
}

double grbl_transition_time(const GrblSettings *s, const Line *prev, const Line *next) {
    if (!next) return 0.0;
    if (!prev) return 0.0;
    LineMotion pm = grbl_line_motion(s, prev);
    LineMotion nm = grbl_line_motion(s, next);
    return grbl_transition_time_m(s, &pm, &nm);
}
