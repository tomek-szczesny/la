#include "inset.h"

#include "clipper2_wrap.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define INSET_SCALE 1000.0 /* 1 unit = 0.001 mm */
#define INSET_MIN_AREA_MM2 0.0001

static long long inset_units(float mm) {
    double v = (double)mm * INSET_SCALE;
    return (long long)(v >= 0.0 ? (v + 0.5) : (v - 0.5));
}

static float inset_mm(int64_t units) {
    return (float)((double)units / INSET_SCALE);
}

void inpoly_init(InPoly *p) {
    p->pts = NULL;
    p->count = 0;
    p->cap = 0;
}

void inpoly_free(InPoly *p) {
    if (!p) return;
    free(p->pts);
    p->pts = NULL;
    p->count = 0;
    p->cap = 0;
}

void inpoly_clear(InPoly *p) {
    if (!p) return;
    p->count = 0;
}

void inpoly_push(InPoly *p, float x, float y) {
    if (!p) return;
    if (p->count >= p->cap) {
        int ncap = p->cap ? p->cap * 2 : 16;
        InPt *n = (InPt *)realloc(p->pts, (size_t)ncap * sizeof(InPt));
        if (!n) return;
        p->pts = n;
        p->cap = ncap;
    }
    p->pts[p->count].x = x;
    p->pts[p->count].y = y;
    p->count++;
}

void inpolyset_init(InPolySet *s) {
    if (!s) return;
    s->items = NULL;
    s->count = 0;
    s->cap = 0;
}

void inpolyset_free(InPolySet *s) {
    if (!s) return;
    for (int i = 0; i < s->count; i++) inpoly_free(&s->items[i]);
    free(s->items);
    s->items = NULL;
    s->count = 0;
    s->cap = 0;
}

void inpolyset_push(InPolySet *s, InPoly poly) {
    if (!s) return;
    if (s->count >= s->cap) {
        int ncap = s->cap ? s->cap * 2 : 8;
        InPoly *n = (InPoly *)realloc(s->items, (size_t)ncap * sizeof(InPoly));
        if (!n) {
            inpoly_free(&poly);
            return;
        }
        s->items = n;
        s->cap = ncap;
    }
    s->items[s->count++] = poly;
}

double inpoly_area(const InPoly *p) {
    if (!p || p->count < 3) return 0.0;
    double a = 0.0;
    for (int i = 0; i < p->count; i++) {
        int j = (i + 1) % p->count;
        a += (double)p->pts[i].x * (double)p->pts[j].y - (double)p->pts[j].x * (double)p->pts[i].y;
    }
    return 0.5 * a;
}

static InPoly inpoly_from_c2(const c2_path64 *path) {
    InPoly out;
    inpoly_init(&out);
    if (!path || !path->pts || path->count < 3) return out;
    for (int i = 0; i < path->count; i++) {
        inpoly_push(&out, inset_mm(path->pts[i].x), inset_mm(path->pts[i].y));
    }
    /* drop closing duplicate if present */
    while (out.count > 1) {
        float dx = out.pts[0].x - out.pts[out.count - 1].x;
        float dy = out.pts[0].y - out.pts[out.count - 1].y;
        if (dx * dx + dy * dy > 1e-8f) break;
        out.count--;
    }
    return out;
}

static double c2_paths_abs_area(const c2_paths64 *res) {
    double total = 0.0;
    if (!res) return 0.0;
    for (int i = 0; i < res->count; i++) {
        const c2_path64 *p = &res->items[i];
        if (!p || p->count < 3) continue;
        long double a = 0.0;
        for (int j = 0; j < p->count; j++) {
            int k = (j + 1) % p->count;
            a += (long double)p->pts[j].x * (long double)p->pts[k].y - (long double)p->pts[k].x * (long double)p->pts[j].y;
        }
        if (a < 0) a = -a;
        total += (double)(a * 0.5) / (INSET_SCALE * INSET_SCALE);
    }
    return total;
}

typedef struct { double minx, miny, maxx, maxy; int valid; } InBBox;

static void bbox_init(InBBox *b) { b->minx=b->miny=1e300; b->maxx=b->maxy=-1e300; b->valid=0; }
static void bbox_add(InBBox *b, double x, double y) {
    if (x < b->minx) b->minx = x; if (x > b->maxx) b->maxx = x;
    if (y < b->miny) b->miny = y; if (y > b->maxy) b->maxy = y; b->valid = 1;
}
static void bbox_add_poly(InBBox *b, const InPoly *p) {
    if (!p) return;
    for (int i = 0; i < p->count; i++) bbox_add(b, p->pts[i].x, p->pts[i].y);
}
static void bbox_add_set(InBBox *b, const InPolySet *s) {
    if (!s) return;
    for (int i = 0; i < s->count; i++) bbox_add_poly(b, &s->items[i]);
}
static void bbox_add_c2(InBBox *b, const c2_paths64 *res) {
    if (!res) return;
    for (int i = 0; i < res->count; i++) {
        const c2_path64 *p = &res->items[i];
        if (!p || !p->pts) continue;
        for (int j = 0; j < p->count; j++) {
            bbox_add(b, (double)p->pts[j].x / INSET_SCALE, (double)p->pts[j].y / INSET_SCALE);
        }
    }
}
static int bbox_within(const InBBox *inner, const InBBox *outer, double eps) {
    if (!inner->valid) return 1; /* empty */
    if (!outer->valid) return 1;
    return inner->minx >= outer->minx - eps && inner->miny >= outer->miny - eps &&
           inner->maxx <= outer->maxx + eps && inner->maxy <= outer->maxy + eps;
}

static int c2_result_acceptable(const c2_paths64 *res, const InBBox *orig_bb, double in_abs, int want_inward) {
    if (!res || res->count == 0) return 1; /* collapsed = acceptable for inward */
    double res_area = c2_paths_abs_area(res);
    InBBox bb; bbox_init(&bb); bbox_add_c2(&bb, res);
    if (want_inward) {
        /* inward: must not escape original bbox; area should not grow significantly */
        if (!bbox_within(&bb, orig_bb, 0.02)) return 0;
        if (res_area > in_abs * 1.01) return 0;
        return 1;
    } else {
        /* outward: area should not shrink significantly */
        if (res_area < in_abs * 0.99) return 0;
        return 1;
    }
}

void inset_polygon(const InPoly *in, float delta_mm, int join_type, double miter_limit, InPolySet *out) {
    if (!in || !out || in->count < 3) return;
    if (fabsf(delta_mm) < 1e-6f) return;

    double area = inpoly_area(in);
    if (fabs(area) < INSET_MIN_AREA_MM2) return;

    /* Orientation-independent: negative delta_mm means inward (shrink). */
    long long step_units = inset_units((float)fabs((double)delta_mm));
    if (step_units <= 0) return;
    int want_inward = (delta_mm < 0.0f) ? 1 : 0;
    long long delta_units;
    if (want_inward) {
        /* SVG Y-down shoelace: positive area => positive delta shrinks here. */
        delta_units = (area > 0.0) ? step_units : -step_units;
    } else {
        delta_units = (area > 0.0) ? -step_units : step_units;
    }

    c2_pt64 *pts = (c2_pt64 *)malloc((size_t)in->count * sizeof(c2_pt64));
    if (!pts) return;
    for (int i = 0; i < in->count; i++) {
        pts[i].x = (int64_t)inset_units(in->pts[i].x);
        pts[i].y = (int64_t)inset_units(in->pts[i].y);
    }

    InBBox orig_bb; bbox_init(&orig_bb); bbox_add_poly(&orig_bb, in);
    double in_abs = fabs(area);

    c2_paths64 res = c2_offset_path(pts, in->count, delta_units, join_type, miter_limit);
    if (!c2_result_acceptable(&res, &orig_bb, in_abs, want_inward)) {
        c2_paths64_free(&res);
        res = c2_offset_path(pts, in->count, -delta_units, join_type, miter_limit);
        /* if still not acceptable for inward, drop it (don't emit outsets) */
        if (want_inward && !c2_result_acceptable(&res, &orig_bb, in_abs, want_inward)) {
            c2_paths64_free(&res);
            free(pts);
            return;
        }
    }

    free(pts);

    for (int i = 0; i < res.count; i++) {
        InPoly p = inpoly_from_c2(&res.items[i]);
        if (p.count >= 3 && fabs(inpoly_area(&p)) >= INSET_MIN_AREA_MM2) {
            /* final bbox guard for inward */
            if (want_inward) {
                InBBox pb; bbox_init(&pb); bbox_add_poly(&pb, &p);
                if (!bbox_within(&pb, &orig_bb, 0.02)) { inpoly_free(&p); continue; }
            }
            inpolyset_push(out, p);
        } else {
            inpoly_free(&p);
        }
    }

    c2_paths64_free(&res);
}

static double inpolyset_abs_area(const InPolySet *s) {
    double total = 0.0;
    if (!s) return 0.0;
    for (int i = 0; i < s->count; i++) total += fabs(inpoly_area(&s->items[i]));
    return total;
}

static void inset_polygon_set_once(const InPolySet *in, float delta_mm, int join_type, double miter_limit, InPolySet *out) {
    if (!in || !out || in->count == 0) return;
    /* Build c2 paths */
    c2_path64 *paths = (c2_path64 *)calloc((size_t)in->count, sizeof(c2_path64));
    if (!paths) return;
    for (int i = 0; i < in->count; i++) {
        const InPoly *p = &in->items[i];
        if (!p || p->count < 3) { paths[i].pts=NULL; paths[i].count=0; continue; }
        paths[i].pts = (c2_pt64 *)malloc((size_t)p->count * sizeof(c2_pt64));
        if (!paths[i].pts) { paths[i].count = 0; continue; }
        paths[i].count = p->count;
        for (int j = 0; j < p->count; j++) {
            paths[i].pts[j].x = (int64_t)inset_units(p->pts[j].x);
            paths[i].pts[j].y = (int64_t)inset_units(p->pts[j].y);
        }
    }

    int want_inward = (delta_mm < 0.0f) ? 1 : 0;
    long long step_units = inset_units((float)fabs((double)delta_mm));
    if (step_units <= 0) {
        for (int i = 0; i < in->count; i++) free(paths[i].pts);
        free(paths);
        return;
    }

    double in_abs = inpolyset_abs_area(in);
    InBBox orig_bb; bbox_init(&orig_bb); bbox_add_set(&orig_bb, in);

    /* Bbox-first direction selection (foolproof against miter-spike outsets). */
    long long delta_units = want_inward ? step_units : -step_units;
    c2_paths64 res = c2_offset_paths(paths, in->count, delta_units, join_type, miter_limit);
    if (!c2_result_acceptable(&res, &orig_bb, in_abs, want_inward)) {
        c2_paths64_free(&res);
        res = c2_offset_paths(paths, in->count, -delta_units, join_type, miter_limit);
        if (want_inward && !c2_result_acceptable(&res, &orig_bb, in_abs, want_inward)) {
            c2_paths64_free(&res);
            for (int i = 0; i < in->count; i++) free(paths[i].pts);
            free(paths);
            return;
        }
    }

    for (int i = 0; i < in->count; i++) free(paths[i].pts);
    free(paths);

    for (int i = 0; i < res.count; i++) {
        InPoly p = inpoly_from_c2(&res.items[i]);
        if (p.count >= 3 && fabs(inpoly_area(&p)) >= INSET_MIN_AREA_MM2) {
            if (want_inward) {
                InBBox pb; bbox_init(&pb); bbox_add_poly(&pb, &p);
                if (!bbox_within(&pb, &orig_bb, 0.02)) { inpoly_free(&p); continue; }
            }
            inpolyset_push(out, p);
        } else {
            inpoly_free(&p);
        }
    }
    c2_paths64_free(&res);
}

void inset_polygon_rings(const InPoly *in, float step_mm, int join_type, double miter_limit, InPolySet *out) {
    if (!in || !out || in->count < 3 || step_mm <= 0.0f) return;
    InPolySet set;
    inpolyset_init(&set);
    InPoly base;
    inpoly_init(&base);
    for (int i = 0; i < in->count; i++) inpoly_push(&base, in->pts[i].x, in->pts[i].y);
    if (base.count < 3) { inpoly_free(&base); inpolyset_free(&set); return; }
    inpolyset_push(&set, base);
    inset_polygon_set_rings(&set, step_mm, join_type, miter_limit, out);
    inpolyset_free(&set);
}

void inset_polygon_set_rings(const InPolySet *in, float step_mm, int join_type, double miter_limit, InPolySet *out) {
    if (!in || !out || in->count == 0 || step_mm <= 0.0f) return;

    InBBox orig_bb; bbox_init(&orig_bb); bbox_add_set(&orig_bb, in);

    /* Copy input as current set */
    InPolySet cur;
    inpolyset_init(&cur);
    for (int i = 0; i < in->count; i++) {
        const InPoly *src = &in->items[i];
        if (!src || src->count < 3) continue;
        InPoly copy; inpoly_init(&copy);
        for (int k = 0; k < src->count; k++) inpoly_push(&copy, src->pts[k].x, src->pts[k].y);
        inpolyset_push(&cur, copy);
    }
    if (cur.count == 0) { inpolyset_free(&cur); return; }

    for (int iter = 0; iter < 100000 && cur.count > 0; iter++) {
        InPolySet next;
        inpolyset_init(&next);
        inset_polygon_set_once(&cur, -step_mm, join_type, miter_limit, &next);

        if (next.count == 0) { inpolyset_free(&next); break; }

        /* append to output and keep as next current */
        InPolySet next2;
        inpolyset_init(&next2);
        for (int j = 0; j < next.count; j++) {
            InPoly *p = &next.items[j];
            if (p->count < 3 || fabs(inpoly_area(p)) < INSET_MIN_AREA_MM2) continue;
            /* foolproof guard: never emit a ring outside the original shape bbox */
            InBBox pb; bbox_init(&pb); bbox_add_poly(&pb, p);
            if (!bbox_within(&pb, &orig_bb, 0.02)) continue;
            InPoly c1, c2; inpoly_init(&c1); inpoly_init(&c2);
            for (int k = 0; k < p->count; k++) { inpoly_push(&c1, p->pts[k].x, p->pts[k].y); inpoly_push(&c2, p->pts[k].x, p->pts[k].y); }
            inpolyset_push(out, c1);
            inpolyset_push(&next2, c2);
        }
        inpolyset_free(&next);
        inpolyset_free(&cur);
        cur = next2;
    }
    inpolyset_free(&cur);
}
