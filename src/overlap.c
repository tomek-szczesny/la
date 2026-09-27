#include "overlap.h"

// Two cuts only conflict where they genuinely share length. A shared endpoint is
// an adjacency, not an overlap, so anything this short is left alone. This is
// the fix for the old seam bug, which merged straight through a seam.
#define POS_EPS 1e-6f

// Strengths this close count as the same rate.
#define RATIO_EPS 1e-3f

// Power per unit of feed. A cut with no feed rate has no meaningful ratio, so
// fall back to raw power rather than dividing by zero.
static float strength(Line l) {
    return l.f > 0 ? l.s / l.f : l.s;
}

// Who owns the contested part of an overlap: the higher rate wins, and at equal
// rate the gentler feed wins. When neither feed is known the earlier line wins,
// so the outcome never depends on the order the pairs get tried in.
static int wins(Line a, Line b) {
    float sa = strength(a), sb = strength(b);
    if (fabsf(sa - sb) > RATIO_EPS) return sa > sb;
    if (a.f > 0 && b.f > 0) return a.f <= b.f;
    return 1;
}

// A 1-D frame along a line, measured from that line's start.
typedef struct {
    float ux, uy;   // unit direction
    float ox, oy;   // origin, the line's start
} Axis;

static float axis_pos(Axis ax, float x, float y) {
    return (x - ax.ox) * ax.ux + (y - ax.oy) * ax.uy;
}

// The stretch of `l` between axis positions p and q, built from l's own
// endpoints so it keeps l's power and its own direction.
static Line between(Line l, Axis ax, float p, float q) {
    float s = axis_pos(ax, l.x0, l.y0);
    float e = axis_pos(ax, l.x1, l.y1);
    float d = e - s;              // signed, so a reversed cut works
    Line r = l;
    // Hand back l's own endpoint whenever the request lands exactly on it. The
    // interpolation is exact at t=0 but not at t=1, since x0 + (x1 - x0) need
    // not be x1, so a whole-line merge would otherwise nudge the endpoint.
    if (p != s) {
        float t = (p - s) / d;
        r.x0 = l.x0 + t * (l.x1 - l.x0);
        r.y0 = l.y0 + t * (l.y1 - l.y0);
    }
    if (q != e) {
        float t = (q - s) / d;
        r.x1 = l.x0 + t * (l.x1 - l.x0);
        r.y1 = l.y0 + t * (l.y1 - l.y0);
    }
    return r;
}

// Resolve one pair of collinear cuts that really overlap. Writes the pieces
// standing in for `a` first and the pieces standing in for `b` after them, and
// returns how many there are in total; 0 means the two only touch, so leave them
// be. Only the loser can come apart, so three slots always suffice.
static int resolve_pair(Line a, Line b, Line out[3]) {
    float dx = a.x1 - a.x0, dy = a.y1 - a.y0;
    float len = hypotf(dx, dy);
    if (len < 1e-4f) return 0;              // degenerate: nothing to compare

    Axis ax = { dx / len, dy / len, a.x0, a.y0 };

    float a0 = axis_pos(ax, a.x0, a.y0), a1 = axis_pos(ax, a.x1, a.y1);
    float b0 = axis_pos(ax, b.x0, b.y0), b1 = axis_pos(ax, b.x1, b.y1);
    if (a0 > a1) { float t = a0; a0 = a1; a1 = t; }   // a cut may run backwards
    if (b0 > b1) { float t = b0; b0 = b1; b1 = t; }

    float lo = fmaxf(a0, b0), hi = fminf(a1, b1);
    if (hi - lo <= POS_EPS) return 0;                 // adjacent, or apart

    // Identical cut parameters give the same result wherever they meet, so join
    // them into one line instead of cutting the same depth twice. S and F come
    // straight from the input text and are never computed, so comparing them
    // exactly is safe. Note this deliberately requires real shared length: a
    // zero-length intersection is an adjacency, and two different cuts meeting
    // at a seam have to stay apart or the weaker one is lost.
    if (a.s == b.s && a.f == b.f) {
        out[0] = between(a, ax, fminf(a0, b0), fmaxf(a1, b1));
        return 1;
    }

    // Otherwise the stronger cut owns the overlap and the weaker one keeps what
    // sticks out beyond it, which is how a cut buried inside a longer one turns
    // into two stubs with a gap between them.
    int n = 0;
    if (wins(a, b)) {
        out[n++] = a;
        if (b0 < lo - POS_EPS) out[n++] = between(b, ax, b0, lo);
        if (b1 > hi + POS_EPS) out[n++] = between(b, ax, hi, b1);
    } else {
        if (a0 < lo - POS_EPS) out[n++] = between(a, ax, a0, lo);
        if (a1 > hi + POS_EPS) out[n++] = between(a, ax, hi, a1);
        out[n++] = b;
    }
    return n;
}

// Stand entries i and j down to the k resolved pieces in p. Dropping both
// originals first and inserting at i is what keeps everything between them
// exactly where it was, and so keeps the order of the input.
static int splice(Line *a, int n, int i, int j, Line *p, int k) {
    memmove(&a[j],     &a[j + 1], (n - j - 1) * sizeof(Line));  n--;
    memmove(&a[i],     &a[i + 1], (n - i - 1) * sizeof(Line));  n--;
    memmove(&a[i + k], &a[i],     (n - i)     * sizeof(Line));
    memcpy(&a[i], p, k * sizeof(Line));
    return n + k;
}

void remove_overlapping_lines(Line **lines, int *count, OverlapStats *stats) {
    Line *a = *lines;
    int n_in = *count;
    int n = n_in, cap = n_in;
    int conflicts = 0, boundaries = 0;

    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; ) {
            if (!are_collinear(&a[i], &a[j])) { j++; continue; }

            Line p[3];
            int k = resolve_pair(a[i], a[j], p);
            if (k == 0) { j++; continue; }

            if (n + k > cap) {                        // room for the new line
                cap = (n + k) * 2;
                a = realloc(a, cap * sizeof(Line));
            }
            conflicts++;
            boundaries += k - 1;                      // each stub is a power change
            n = splice(a, n, i, j, p, k);
            j = i + 1;                                 // new pieces get checked too
        }
    }

    *lines = a;
    *count = n;
    if (stats) {
        stats->lines_in = n_in;
        stats->lines_out = n;
        stats->conflicts = conflicts;
        stats->boundaries = boundaries;
    }
}
