#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <stdatomic.h>
#include <math.h>
#include <pthread.h>
#include <string.h>

#include "gcode.h"
#include "line.h"
#include "grbl.h"
#include "util.h"

/* ============================================================================
 * GLOBALS
 * ============================================================================ */

static volatile sig_atomic_t timeout = 0;

static GrblSettings g_settings;
static double g_vx_max = 0.0; /* mm/s */
static double g_vy_max = 0.0; /* mm/s */

typedef struct {
    Line line;     /* original line */
    double strength;
    int group;
} Item;

typedef struct {
    int *indices;      /* indices into items[] */
    int count;
    double strength;   /* representative (min/first) */
    /* result */
    int *order;        /* permutation of indices[] positions? easier: store item indices in order */
    unsigned char *rev;/* reverse flag per output slot */
    double cost;       /* total transition time (seconds) */
} Group;

static Item *g_items = NULL;
static int g_item_count = 0;

static void sig_handler(int sig) {
    (void)sig;
    timeout = 1;
}

static inline double strength_of(const Line *l) {
    double f = (double)l->f;
    double s = (double)l->s;
    if (fabs(f) < 1e-9) {
        /* No feed rate: treat as very strong (cut) to avoid division by zero. */
        return (fabs(s) < 1e-9) ? 0.0 : 1e30;
    }
    return s / f;
}

static inline int same_strength(double a, double b) {
    double denom = fabs(a);
    if (fabs(b) > denom) denom = fabs(b);
    if (denom < 1e-12) return 1;
    return fabs(a - b) / denom <= 0.01; /* 1% tolerance */
}

typedef struct { double s; int i; } StrengthIdx;
static int cmp_si_strength(const void *pa, const void *pb) {
    const StrengthIdx *a = (const StrengthIdx *)pa;
    const StrengthIdx *b = (const StrengthIdx *)pb;
    if (a->s < b->s) return -1;
    if (a->s > b->s) return 1;
    if (a->i < b->i) return -1;
    if (a->i > b->i) return 1;
    return 0;
}

static inline Line directed_line(const Line *l, int rev) {
    Line out = *l;
    if (rev) {
        out.x0 = l->x1; out.y0 = l->y1;
        out.x1 = l->x0; out.y1 = l->y0;
    }
    return out;
}

static inline double dist2_to_origin(float x, float y) {
    return (double)x * (double)x + (double)y * (double)y;
}

static double sequence_cost(const Line *lines, int n) {
    double total = 0.0;
    int have_prev = 0;
    Line prev;
    for (int i = 0; i < n; i++) {
        if (!have_prev) {
            /* First line: assumed to start at nominal speed. */
            prev = lines[i];
            have_prev = 1;
        } else {
            total += grbl_transition_time(&g_settings, &prev, &lines[i]);
            prev = lines[i];
        }
    }
    return total;
}

static double group_cost(const Group *g) {
    double total = 0.0;
    Line prev;
    int have_prev = 0;
    for (int i = 0; i < g->count; i++) {
        Line cur = directed_line(&g_items[g->order[i]].line, g->rev[i]);
        if (!have_prev) {
            /* First line in group: assumed to start at nominal speed. */
            total += 0.0;
            prev = cur;
            have_prev = 1;
        } else {
            total += grbl_transition_time(&g_settings, &prev, &cur);
            prev = cur;
        }
    }
    return total;
}

static void optimize_group(Group *g, Progress *progress) {
    int n = g->count;
    g->cost = 0.0;
    if (n <= 0) return;

    int *visited = (int *)calloc((size_t)n, sizeof(int));
    int *order = (int *)malloc((size_t)n * sizeof(int));
    unsigned char *rev = (unsigned char *)malloc((size_t)n * sizeof(unsigned char));
    if (!visited || !order || !rev) {
        free(visited); free(order); free(rev);
        /* fallback: identity */
        for (int i = 0; i < n; i++) { g->order[i] = g->indices[i]; g->rev[i] = 0; }
        g->cost = group_cost(g);
        return;
    }

    /* Precompute motion data for both directions. */
    LineMotion *fwd = (LineMotion *)malloc((size_t)n * sizeof(LineMotion));
    LineMotion *revm = (LineMotion *)malloc((size_t)n * sizeof(LineMotion));
    if (!fwd || !revm) {
        free(fwd); free(revm); free(visited); free(order); free(rev);
        for (int i = 0; i < n; i++) { g->order[i] = g->indices[i]; g->rev[i] = 0; }
        g->cost = group_cost(g);
        return;
    }
    for (int i = 0; i < n; i++) {
        const Line *l = &g_items[g->indices[i]].line;
        Line lf = directed_line(l, 0);
        Line lr = directed_line(l, 1);
        fwd[i] = grbl_line_motion(&g_settings, &lf);
        revm[i] = grbl_line_motion(&g_settings, &lr);
    }

    /* Single start: line/config whose entry point is closest to (0,0). */
    int best_i = 0;
    int best_rev = 0;
    double best_d2 = 1e300;
    for (int i = 0; i < n; i++) {
        const Line *l = &g_items[g->indices[i]].line;
        double d0 = dist2_to_origin(l->x0, l->y0);
        double d1 = dist2_to_origin(l->x1, l->y1);
        if (d0 < best_d2) { best_d2 = d0; best_i = i; best_rev = 0; }
        if (d1 < best_d2) { best_d2 = d1; best_i = i; best_rev = 1; }
    }

    int out_n = 0;
    visited[best_i] = 1;
    order[out_n] = g->indices[best_i];
    rev[out_n] = (unsigned char)best_rev;
    out_n++;

    LineMotion prev_motion = best_rev ? revm[best_i] : fwd[best_i];
    double total = 0.0;

    for (int iter = 1; iter < n; iter++) {
        if (timeout) break;
        if (progress && (iter & 127) == 0) progress_update(progress, iter);

        double best_t = 1e300;
        int best_next = -1;
        int best_next_rev = 0;

        for (int j = 0; j < n; j++) {
            if (visited[j]) continue;
            if (timeout) break;

            /* forward */
            {
                /* Cheap lower bound: G0 time >= max(|dx|/vx_max, |dy|/vy_max).
                 * This is the axis-limited cruise-time bound for the rapid move
                 * (ignores accel/junction and cut penalties, which can only add). */
                double dxg = fwd[j].x0 - prev_motion.x1;
                double dyg = fwd[j].y0 - prev_motion.y1;
                double lb = fmax(fabs(dxg) / g_vx_max, fabs(dyg) / g_vy_max);
                if (lb < best_t) {
                    double t = grbl_transition_time_mg(&g_settings, &prev_motion, &fwd[j], dxg, dyg);
                    if (t < best_t) { best_t = t; best_next = j; best_next_rev = 0; if (t <= 0.0) break; }
                }
            }
            /* reverse */
            {
                double dxg = revm[j].x0 - prev_motion.x1;
                double dyg = revm[j].y0 - prev_motion.y1;
                double lb = fmax(fabs(dxg) / g_vx_max, fabs(dyg) / g_vy_max);
                if (lb < best_t) {
                    double t = grbl_transition_time_mg(&g_settings, &prev_motion, &revm[j], dxg, dyg);
                    if (t < best_t) { best_t = t; best_next = j; best_next_rev = 1; if (t <= 0.0) break; }
                }
            }
        }

        if (best_next < 0) {
            /* timeout or no candidate; append remaining in original order */
            break;
        }

        visited[best_next] = 1;
        order[out_n] = g->indices[best_next];
        rev[out_n] = (unsigned char)best_next_rev;
        out_n++;
        prev_motion = best_next_rev ? revm[best_next] : fwd[best_next];
        total += best_t;
    }

    /* Append any unvisited items (timeout / partial result) in original order. */
    for (int j = 0; j < n; j++) {
        if (!visited[j]) {
            order[out_n] = g->indices[j];
            rev[out_n] = 0;
            out_n++;
        }
    }

    for (int i = 0; i < n; i++) {
        g->order[i] = order[i];
        g->rev[i] = rev[i];
    }
    /* Compute actual total cost for the final sequence (includes appended tail). */
    g->cost = group_cost(g);
    (void)total;

    free(fwd);
    free(revm);
    free(visited);
    free(order);
    free(rev);

    if (progress) progress_finish(progress);
}

typedef struct {
    Group *groups;
    Progress *progress;
    int start;
    int end;
} WorkerArg;

static void *worker_run(void *arg) {
    WorkerArg *w = (WorkerArg *)arg;
    for (int i = w->start; i < w->end; i++) {
        if (timeout) {
            /* Still produce valid identity output for remaining groups. */
            for (int k = i; k < w->end; k++) {
                Group *g = &w->groups[k];
                for (int j = 0; j < g->count; j++) {
                    g->order[j] = g->indices[j];
                    g->rev[j] = 0;
                }
                g->cost = group_cost(g);
                if (w->progress) progress_finish(&w->progress[k]);
            }
            break;
        }
        optimize_group(&w->groups[i], w->progress ? &w->progress[i] : NULL);
    }
    return NULL;
}

int main(void) {
    /* Signal handling to exit the process earlier */
    struct sigaction sa = {0};
    sa.sa_handler = sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    grbl_load_settings(&g_settings);
    g_vx_max = g_settings.max_rate_x / 60.0;
    g_vy_max = g_settings.max_rate_y / 60.0;

    int line_count = 0;
    Line *lines = parse_gcode_file(&line_count);
    if (!lines) {
        fprintf(stderr, "[la_opt] Failed to parse gcode file\n");
        return 1;
    }

    g_item_count = line_count;
    g_items = (Item *)malloc((size_t)g_item_count * sizeof(Item));
    if (!g_items) {
        fprintf(stderr, "[la_opt] Out of memory\n");
        free(lines);
        return 1;
    }
    for (int i = 0; i < g_item_count; i++) {
        g_items[i].line = lines[i];
        g_items[i].strength = strength_of(&lines[i]);
        g_items[i].group = -1;
    }

    /* Group lines by strength (1% tolerance). */
    /* Sort items by strength while keeping track? Easier: build index array sorted by strength. */
    int *idx = (int *)malloc((size_t)g_item_count * sizeof(int));
    if (!idx) { fprintf(stderr, "[la_opt] Out of memory\n"); free(g_items); free(lines); return 1; }
    for (int i = 0; i < g_item_count; i++) idx[i] = i;

    /* Sort indices by strength. */
    StrengthIdx *sarr = (StrengthIdx *)malloc((size_t)g_item_count * sizeof(StrengthIdx));
    if (!sarr) { fprintf(stderr, "[la_opt] Out of memory\n"); free(idx); free(g_items); free(lines); return 1; }
    for (int i = 0; i < g_item_count; i++) { sarr[i].s = g_items[i].strength; sarr[i].i = i; }
    qsort(sarr, (size_t)g_item_count, sizeof(StrengthIdx), cmp_si_strength);
    for (int i = 0; i < g_item_count; i++) idx[i] = sarr[i].i;
    free(sarr);

    /* Split into groups */
    int group_cap = 8;
    int group_count = 0;
    Group *groups = (Group *)calloc((size_t)group_cap, sizeof(Group));
    if (!groups) { fprintf(stderr, "[la_opt] Out of memory\n"); free(idx); free(g_items); free(lines); return 1; }

    for (int i = 0; i < g_item_count; i++) {
        int ii = idx[i];
        if (group_count == 0 || !same_strength(groups[group_count - 1].strength, g_items[ii].strength)) {
            if (group_count >= group_cap) {
                group_cap *= 2;
                Group *ng = (Group *)realloc(groups, (size_t)group_cap * sizeof(Group));
                if (!ng) { fprintf(stderr, "[la_opt] Out of memory\n"); break; }
                /* zero new */
                for (int z = group_count; z < group_cap; z++) memset(&ng[z], 0, sizeof(Group));
                groups = ng;
            }
            groups[group_count].strength = g_items[ii].strength;
            groups[group_count].indices = NULL;
            groups[group_count].count = 0;
            groups[group_count].order = NULL;
            groups[group_count].rev = NULL;
            groups[group_count].cost = 0.0;
            group_count++;
        }
        Group *g = &groups[group_count - 1];
        int *ni = (int *)realloc(g->indices, (size_t)(g->count + 1) * sizeof(int));
        if (!ni) { fprintf(stderr, "[la_opt] Out of memory\n"); break; }
        g->indices = ni;
        g->indices[g->count++] = ii;
        g_items[ii].group = group_count - 1;
    }
    free(idx);

    /* Allocate result arrays per group */
    for (int gi = 0; gi < group_count; gi++) {
        Group *g = &groups[gi];
        g->order = (int *)malloc((size_t)g->count * sizeof(int));
        g->rev = (unsigned char *)malloc((size_t)g->count * sizeof(unsigned char));
        if (!g->order || !g->rev) { fprintf(stderr, "[la_opt] Out of memory\n"); return 1; }
        for (int j = 0; j < g->count; j++) { g->order[j] = g->indices[j]; g->rev[j] = 0; }
    }

    fprintf(stderr, "[la_opt] Loaded %d lines in %d strength group(s).\n", g_item_count, group_count);
    for (int gi = 0; gi < group_count; gi++) {
        fprintf(stderr, "[la_opt]   group %d: strength=%.6g lines=%d\n", gi + 1, groups[gi].strength, groups[gi].count);
    }
    fprintf(stderr, "[la_opt] If you feel impatient, hit Ctrl+C at any time to abort,\n");
    fprintf(stderr, "[la_opt] keeping the best valid result found so far.\n");

    /* Before-optimization estimate (original file order). */
    double before_cost = sequence_cost(lines, line_count);
    fprintf(stderr, "[la_opt] Estimated transition time before optimization: %.3f s\n", before_cost);

    /* Progress reporters (published by workers, printed by main). */
    Progress *progress = (Progress *)calloc((size_t)(group_count > 0 ? group_count : 1), sizeof(Progress));
    char (*plabels)[32] = (char (*)[32])calloc((size_t)(group_count > 0 ? group_count : 1), 32);
    if (progress && plabels) {
        for (int gi = 0; gi < group_count; gi++) {
            snprintf(plabels[gi], 32, "group %d", gi + 1);
            progress_init(&progress[gi], plabels[gi], groups[gi].count);
        }
    }

    /* Optimize groups. Main thread reports progress while workers run. */
    if (group_count > 0) {
        pthread_t *threads = (pthread_t *)calloc((size_t)group_count, sizeof(pthread_t));
        WorkerArg *args = (WorkerArg *)calloc((size_t)group_count, sizeof(WorkerArg));
        int *started = (int *)calloc((size_t)group_count, sizeof(int));
        if (!threads || !args || !started) {
            /* fallback: sequential */
            for (int gi = 0; gi < group_count; gi++) optimize_group(&groups[gi], progress ? &progress[gi] : NULL);
            if (progress) progress_fprint(stderr, "[la_opt]", progress, group_count);
            free(threads);
            free(args);
            free(started);
        } else {
            for (int gi = 0; gi < group_count; gi++) {
                args[gi].groups = groups;
                args[gi].progress = progress;
                args[gi].start = gi;
                args[gi].end = gi + 1;
                if (pthread_create(&threads[gi], NULL, worker_run, &args[gi]) == 0) {
                    started[gi] = 1;
                } else {
                    /* fallback for this group */
                    optimize_group(&groups[gi], progress ? &progress[gi] : NULL);
                }
            }
            if (progress) {
                int elapsed = 0;
                while (!progress_all_done(progress, group_count)) {
                    progress_sleep_ms(200);
                    elapsed += 200;
                    if (elapsed >= 500) {
                        progress_fprint(stderr, "[la_opt]", progress, group_count);
                        elapsed = 0;
                    }
                }
                progress_fprint(stderr, "[la_opt]", progress, group_count);
            }
            for (int gi = 0; gi < group_count; gi++) {
                if (started[gi]) pthread_join(threads[gi], NULL);
            }
            free(threads);
            free(args);
            free(started);
        }
    }

    /* Report and emit in ascending-strength order. */
    double total_cost = 0.0;
    for (int gi = 0; gi < group_count; gi++) total_cost += groups[gi].cost;
    fprintf(stderr, "[la_opt] Estimated transition time after optimization: %.3f s\n", total_cost);

    /* Build output line array */
    Line *out = (Line *)malloc((size_t)g_item_count * sizeof(Line));
    if (!out) { fprintf(stderr, "[la_opt] Out of memory\n"); free(lines); free(g_items); return 1; }
    int pos = 0;
    for (int gi = 0; gi < group_count; gi++) {
        Group *g = &groups[gi];
        for (int j = 0; j < g->count; j++) {
            out[pos++] = directed_line(&g_items[g->order[j]].line, g->rev[j]);
        }
    }

    export_gcode(out, pos);
    fprintf(stderr, "[la_opt] Done.\n");

    free(out);
    for (int gi = 0; gi < group_count; gi++) {
        free(groups[gi].indices);
        free(groups[gi].order);
        free(groups[gi].rev);
    }
    free(groups);
    free(progress);
    free(plabels);
    free(g_items);
    free(lines);
    return 0;
}
