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
void inpoly_clear(InPoly *p);
void inpoly_push(InPoly *p, float x, float y);

void inpolyset_init(InPolySet *s);
void inpolyset_free(InPolySet *s);
void inpolyset_push(InPolySet *s, InPoly poly);

/* Signed area (shoelace). Positive = CCW in this coordinate space. */
double inpoly_area(const InPoly *p);

/*
 * Offset a closed polygon by delta_mm.
 * delta_mm < 0 shrinks inward, delta_mm > 0 expands outward (orientation-independent).
 * join_type: 0=miter,1=square,2=bevel,3=round. miter_limit used for miter joins.
 * Appends resulting polygons to out (may produce 0..N polygons).
 */
void inset_polygon(const InPoly *in, float delta_mm, int join_type, double miter_limit, InPolySet *out);

/*
 * Generate successive inward contour rings, stepping by step_mm each time,
 * starting at step_mm inward from the input polygon.
 * Appends rings to out. Stops when an inset produces no polygons.
 */
void inset_polygon_rings(const InPoly *in, float step_mm, int join_type, double miter_limit, InPolySet *out);

/* Same, but offsets all input paths together (holes/subpaths handled correctly). */
void inset_polygon_set_rings(const InPolySet *in, float step_mm, int join_type, double miter_limit, InPolySet *out);

#endif
