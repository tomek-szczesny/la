#ifndef INSET_H
#define INSET_H

/* Simple polygon inset/contour-fill helper (mm units).
 * Geometry is delegated to Clipper2 via clipper2_wrap (0.001 mm integer units). */

typedef struct {
    float x;
    float y;
} InPt;

typedef struct {
    InPt *pts;
    int count;
    int cap;
} InPoly;

typedef struct {
    InPoly *items;
    int count;
    int cap;
} InPolySet;

void inpoly_init(InPoly *p);
void inpoly_free(InPoly *p);
void inpoly_push(InPoly *p, float x, float y);

void inpolyset_init(InPolySet *s);
void inpolyset_free(InPolySet *s);
void inpolyset_push(InPolySet *s, InPoly poly);

/* Signed area (shoelace). Positive = CCW in this coordinate space. */
double inpoly_area(const InPoly *p);

/*
 * Generate successive inward contour rings for a set of closed polygons,
 * stepping by step_mm each time, starting at step_mm inward.
 * All input paths are offset together so holes/subpaths are handled correctly.
 * Appends rings to out. Stops when an inset produces no polygons.
 */
void inset_polygon_set_rings(const InPolySet *in, float step_mm, int join_type, double miter_limit, InPolySet *out);

#endif
