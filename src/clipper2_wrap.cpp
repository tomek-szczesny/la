#include "clipper2_wrap.h"

#include <cstdlib>
#include <cstring>
#include <new>

#include "clipper2/clipper.h"

using namespace Clipper2Lib;

static c2_paths64 c2_paths64_empty(void) {
    c2_paths64 r;
    r.items = NULL;
    r.count = 0;
    return r;
}

extern "C" void c2_paths64_free(c2_paths64 *p) {
    if (!p) return;
    if (p->items) {
        for (int i = 0; i < p->count; i++) {
            free(p->items[i].pts);
            p->items[i].pts = NULL;
            p->items[i].count = 0;
        }
        free(p->items);
    }
    p->items = NULL;
    p->count = 0;
}

static JoinType c2_join_type(int join_type) {
    switch (join_type) {
        case 1: return JoinType::Square;
        case 2: return JoinType::Bevel;
        case 3: return JoinType::Round;
        case 0:
        default: return JoinType::Miter;
    }
}

static c2_paths64 c2_from_paths64(const Paths64 &paths) {
    c2_paths64 out = c2_paths64_empty();
    if (paths.empty()) return out;

    out.items = (c2_path64 *)calloc(paths.size(), sizeof(c2_path64));
    if (!out.items) return out;
    out.count = (int)paths.size();

    for (size_t i = 0; i < paths.size(); i++) {
        const Path64 &src = paths[i];
        out.items[i].pts = NULL;
        out.items[i].count = 0;
        if (src.empty()) continue;
        out.items[i].pts = (c2_pt64 *)malloc(src.size() * sizeof(c2_pt64));
        if (!out.items[i].pts) {
            /* allocation failure: free what we have and return empty */
            c2_paths64_free(&out);
            return c2_paths64_empty();
        }
        out.items[i].count = (int)src.size();
        for (size_t j = 0; j < src.size(); j++) {
            out.items[i].pts[j].x = src[j].x;
            out.items[i].pts[j].y = src[j].y;
        }
    }
    return out;
}

static Paths64 c2_to_paths64(const c2_path64 *paths, int count) {
    Paths64 out;
    if (!paths || count <= 0) return out;
    out.reserve((size_t)count);
    for (int i = 0; i < count; i++) {
        Path64 p;
        if (!paths[i].pts || paths[i].count <= 0) {
            out.push_back(p);
            continue;
        }
        p.reserve((size_t)paths[i].count);
        for (int j = 0; j < paths[i].count; j++) {
            p.push_back(Point64(paths[i].pts[j].x, paths[i].pts[j].y));
        }
        out.push_back(p);
    }
    return out;
}

extern "C" c2_paths64 c2_offset_path(const c2_pt64 *pts, int count, int64_t delta, int join_type, double miter_limit) {
    if (!pts || count < 3) return c2_paths64_empty();
    try {
        Path64 subj;
        subj.reserve((size_t)count);
        for (int i = 0; i < count; i++) {
            subj.push_back(Point64(pts[i].x, pts[i].y));
        }

        ClipperOffset co;
        co.MiterLimit(miter_limit);
        co.AddPath(subj, c2_join_type(join_type), EndType::Polygon);

        Paths64 solution;
        co.Execute((double)delta, solution);
        return c2_from_paths64(solution);
    } catch (...) {
        return c2_paths64_empty();
    }
}

extern "C" c2_paths64 c2_offset_paths(const c2_path64 *paths, int count, int64_t delta, int join_type, double miter_limit) {
    if (!paths || count <= 0) return c2_paths64_empty();
    try {
        Paths64 subj = c2_to_paths64(paths, count);
        if (subj.empty()) return c2_paths64_empty();

        ClipperOffset co;
        co.MiterLimit(miter_limit);
        co.AddPaths(subj, c2_join_type(join_type), EndType::Polygon);

        Paths64 solution;
        co.Execute((double)delta, solution);
        return c2_from_paths64(solution);
    } catch (...) {
        return c2_paths64_empty();
    }
}
