#include <glib.h>   // base64 decoding
#include <libxml2/libxml/parser.h>
#include <libxml2/libxml/tree.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "line.h"
#include "gcode.h"
#include "png_parser.h"
#include "svg_transform.h"
#include "svg_path.h"
#include "util.h"
#include "inset.h"
#include "grbl.h"

float max_error = 0.01f; /* default overwritten from GRBL settings in main() */

/* Lines array */
int lines_cap = 100;
int lines_count = 0;
Line *lines = NULL;

/* Current emission settings */
static float cur_s = 100.0f;
static float cur_f = 100.0f;

/* Power/feed settings */
static float g_engrave_s = 100.0f;
static float g_engrave_f = 100.0f;
static float g_cut_s = 100.0f;
static float g_cut_f = 100.0f;
static float g_fill_s = 100.0f;
static float g_fill_f = 100.0f;
static float g_fill_pitch = 0.1f;
static float g_image_s = 100.0f;
static float g_image_f = 100.0f;

/* Capture state for fill polygons */
static int capture_mode = 0; /* 0=emit, 1=emit+capture, 2=capture only */
static InPolySet capture_polys;
static int capture_has_poly = 0;
static Matrix capture_transform = {1,0,0,1,0,0};


static void capture_move(float x, float y) {
    if (capture_mode == 0) return;
    /* start new subpolygon */
    InPoly p;
    inpoly_init(&p);
    float tx = x * capture_transform.a + y * capture_transform.c + capture_transform.e;
    float ty = x * capture_transform.b + y * capture_transform.d + capture_transform.f;
    inpoly_push(&p, tx, ty);
    inpolyset_push(&capture_polys, p);
    capture_has_poly = 1;
}

/* Helper: Add a line to the array with transformation applied */
void add_line(float x0, float y0, float x1, float y1, Matrix m) {
    if (capture_mode != 2) {
        if (lines_count >= lines_cap) {
            lines_cap *= 2;
            lines = realloc(lines, lines_cap * sizeof(Line));
        }
        Line line = {x0, y0, x1, y1, cur_s, cur_f};
        transform_line(&line, m);
        lines[lines_count++] = line;
    }

    if (capture_mode != 0) {
        /* Ensure there is a current polygon (some shapes use set_pos then lines) */
        if (!capture_has_poly || capture_polys.count == 0) {
            /* create a polygon starting at transformed p0 */
            InPoly p;
            inpoly_init(&p);
            float tx0 = x0 * capture_transform.a + y0 * capture_transform.c + capture_transform.e;
            float ty0 = x0 * capture_transform.b + y0 * capture_transform.d + capture_transform.f;
            inpoly_push(&p, tx0, ty0);
            inpolyset_push(&capture_polys, p);
            capture_has_poly = 1;
        }
        float tx1 = x1 * capture_transform.a + y1 * capture_transform.c + capture_transform.e;
        float ty1 = x1 * capture_transform.b + y1 * capture_transform.d + capture_transform.f;
        InPoly *cur = &capture_polys.items[capture_polys.count - 1];
        /* avoid duplicate consecutive point */
        if (cur->count == 0 || fabsf(cur->pts[cur->count-1].x - tx1) > 1e-6f || fabsf(cur->pts[cur->count-1].y - ty1) > 1e-6f) {
            inpoly_push(cur, tx1, ty1);
        }
    }
}

/* Get element name */
const char* getname(xmlNodePtr node) {
    return (const char*)node->name;
}

/* Get string attribute (returns empty string if not found) */
static const char* getattrs_buf(xmlNodePtr node, const char *attr, char *buf, size_t bufsize) {
    xmlChar *val = xmlGetProp(node, (const xmlChar*)attr);
    if (!val) { buf[0] = '\0'; return buf; }
    snprintf(buf, bufsize, "%s", (const char*)val);
    xmlFree(val);
    return buf;
}

static const char* getattrs(xmlNodePtr node, const char *attr) {
    static char buf[1024];
    return getattrs_buf(node, attr, buf, sizeof(buf));
}

/* Get float attribute (returns 0 if not found) */
float getattrf(xmlNodePtr node, const char *attr) {
    const char *val = getattrs(node, attr);
    return (*val) ? (float)atof(val) : 0.0f;
}

/* Parse transform attribute and return resulting matrix */
Matrix gettransform(xmlNodePtr node) {
    const char *transform_str = getattrs(node, "transform");
    return parse_transform_string(transform_str);
}

static int parse_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

static int parse_color_rgb(const char *s, int *r, int *g, int *b) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '#') {
        const char *h = s + 1;
        size_t n = strlen(h);
        if (n == 3) {
            int r0=parse_hex_nibble(h[0]), g0=parse_hex_nibble(h[1]), b0=parse_hex_nibble(h[2]);
            if (r0<0||g0<0||b0<0) return 0;
            *r = r0*17; *g = g0*17; *b = b0*17; return 1;
        } else if (n >= 6) {
            int r1=parse_hex_nibble(h[0]), r2=parse_hex_nibble(h[1]);
            int g1=parse_hex_nibble(h[2]), g2=parse_hex_nibble(h[3]);
            int b1=parse_hex_nibble(h[4]), b2=parse_hex_nibble(h[5]);
            if (r1<0||r2<0||g1<0||g2<0||b1<0||b2<0) return 0;
            *r = r1*16+r2; *g = g1*16+g2; *b = b1*16+b2; return 1;
        }
        return 0;
    }
    if (strncasecmp(s, "rgb(", 4) == 0) {
        int rr=0, gg=0, bb=0;
        if (sscanf(s+4, "%d , %d , %d", &rr, &gg, &bb) == 3) {
            if (rr<0) rr=0;
            if (rr>255) rr=255;
            if (gg<0) gg=0;
            if (gg>255) gg=255;
            if (bb<0) bb=0;
            if (bb>255) bb=255;
            *r=rr; *g=gg; *b=bb; return 1;
        }
    }
    if (strcasecmp(s, "red") == 0) { *r=255; *g=0; *b=0; return 1; }
    if (strcasecmp(s, "black") == 0) { *r=0; *g=0; *b=0; return 1; }
    if (strcasecmp(s, "none") == 0) return 0;
    return 0;
}

static int color_is_red(int r, int g, int b) {
    return (r > 200 && g < 100 && b < 100);
}

static const char *style_get_prop(const char *style, const char *name, char *out, size_t outsz) {
    /* find name: value in style string */
    if (!style || !name || !out || outsz == 0) return NULL;
    size_t nlen = strlen(name);
    const char *p = style;
    while (*p) {
        while (*p == ' ' || *p == ';' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        const char *key = p;
        while (*p && *p != ':' && *p != ';') p++;
        if (*p != ':') { if (*p) p++; continue; }
        size_t klen = (size_t)(p - key);
        while (klen > 0 && (key[klen-1] == ' ' || key[klen-1] == '\t')) klen--;
        const char *val = p + 1;
        while (*val == ' ' || *val == '\t') val++;
        const char *end = val;
        while (*end && *end != ';') end++;
        size_t vlen = (size_t)(end - val);
        while (vlen > 0 && (val[vlen-1] == ' ' || val[vlen-1] == '\t')) vlen--;
        if (klen == nlen && strncasecmp(key, name, nlen) == 0) {
            if (vlen >= outsz) vlen = outsz - 1;
            memcpy(out, val, vlen);
            out[vlen] = '\0';
            return out;
        }
        p = end;
    }
    return NULL;
}

typedef struct {
    int has_stroke;
    int stroke_is_red;
    int stroke_is_none;
    int fill_is_none;
} ShapeStyle;

static int node_has_display_none(xmlNodePtr node) {
    char stylebuf[1024];
    const char *style = getattrs_buf(node, "style", stylebuf, sizeof(stylebuf));
    char val[128];
    if (style_get_prop(style, "display", val, sizeof(val)) && strcasecmp(val, "none") == 0) return 1;
    if (style_get_prop(style, "visibility", val, sizeof(val)) && (strcasecmp(val, "hidden") == 0 || strcasecmp(val, "collapse") == 0)) return 1;
    getattrs_buf(node, "display", val, sizeof(val));
    if (strcasecmp(val, "none") == 0) return 1;
    getattrs_buf(node, "visibility", val, sizeof(val));
    if (strcasecmp(val, "hidden") == 0 || strcasecmp(val, "collapse") == 0) return 1;
    return 0;
}

static const char *lookup_style_prop(xmlNodePtr node, const char *name, char *out, size_t outsz) {
    /* check node's style, then node's attribute, then ancestors (inheritance) */
    for (xmlNodePtr cur = node; cur; cur = cur->parent) {
        if (cur->type != XML_ELEMENT_NODE) continue;
        char stylebuf[1024];
        const char *style = getattrs_buf(cur, "style", stylebuf, sizeof(stylebuf));
        char tmp[256];
        if (style_get_prop(style, name, tmp, sizeof(tmp))) {
            /* 'inherit' means keep looking up */
            if (strcasecmp(tmp, "inherit") != 0) {
                strncpy(out, tmp, outsz-1); out[outsz-1] = '\0'; return out;
            }
        } else {
            getattrs_buf(cur, name, tmp, sizeof(tmp));
            if (tmp[0]) {
                if (strcasecmp(tmp, "inherit") != 0) {
                    strncpy(out, tmp, outsz-1); out[outsz-1] = '\0'; return out;
                }
            }
        }
        /* only inherit from ancestors for inheritable props; stroke/fill are inheritable */
        if (cur == node) continue;
        /* continue up */
    }
    return NULL;
}

static void parse_shape_style(xmlNodePtr node, ShapeStyle *ss) {
    memset(ss, 0, sizeof(*ss));

    char stroke_val[128] = "";
    char fill_val[128] = "";
    lookup_style_prop(node, "stroke", stroke_val, sizeof(stroke_val));
    lookup_style_prop(node, "fill", fill_val, sizeof(fill_val));

    const char *stroke = stroke_val;
    const char *fill = fill_val;

    if (stroke && stroke[0]) {
        ss->has_stroke = 1;
        if (strcasecmp(stroke, "none") == 0) {
            ss->stroke_is_none = 1;
        } else {
            int r,g,b;
            if (parse_color_rgb(stroke, &r,&g,&b) && color_is_red(r,g,b)) ss->stroke_is_red = 1;
        }
    } else {
        /* SVG default stroke is none. */
        ss->stroke_is_none = 1;
    }

    if (fill && fill[0]) {
        ss->fill_is_none = (strcasecmp(fill, "none") == 0);
    } else {
        /* SVG default fill is black */
        ss->fill_is_none = 0;
    }
}
static void handle_rect(xmlNodePtr node, Matrix transform) {
    float x = getattrf(node, "x");
    float y = getattrf(node, "y");
    float w = getattrf(node, "width");
    float h = getattrf(node, "height");
    float rx = getattrf(node, "rx");
    float ry = getattrf(node, "ry");

    if (rx == 0) rx = ry;
    if (ry == 0) ry = rx;
    rx = fminf(rx, w * 0.5f);
    ry = fminf(ry, h * 0.5f);

    if (rx == 0 || ry == 0) {
        set_pos(x, y);
        plot_line(x + w, y, transform);
        plot_line(x + w, y + h, transform);
        plot_line(x, y + h, transform);
        plot_line(x, y, transform);
        return;
    }

    set_pos(x+rx, y);
    plot_arc(rx, ry, 0, 0, 0, x, y + ry, transform, max_error);
    plot_line(x, y + h - ry, transform);
    plot_arc(rx, ry, 0, 0, 0, x + rx, y + h, transform, max_error);
    plot_line(x + w - rx, y + h, transform);
    plot_arc(rx, ry, 0, 0, 0, x + w, y + h - ry, transform, max_error);
    plot_line(x + w, y + ry, transform);
    plot_arc(rx, ry, 0, 0, 0, x + w - rx, y, transform, max_error);
    plot_line(x + rx, y, transform);
}

static void handle_circle(xmlNodePtr node, Matrix transform) {
    float cx = getattrf(node, "cx");
    float cy = getattrf(node, "cy");
    float r = getattrf(node, "r");
    float k = BEZIER_CIRCLE_K * r;

    set_pos(cx+r, cy);
    plot_cubic_bezier(cx + r, cy + k, cx + k, cy + r, cx, cy + r, transform, max_error);
    plot_cubic_bezier(cx - k, cy + r, cx - r, cy + k, cx - r, cy, transform, max_error);
    plot_cubic_bezier(cx - r, cy - k, cx - k, cy - r, cx, cy - r, transform, max_error);
    plot_cubic_bezier(cx + k, cy - r, cx + r, cy - k, cx + r, cy, transform, max_error);
}

static void handle_ellipse(xmlNodePtr node, Matrix transform) {
    float cx = getattrf(node, "cx");
    float cy = getattrf(node, "cy");
    float rx = getattrf(node, "rx");
    float ry = getattrf(node, "ry");
    float kx = BEZIER_CIRCLE_K * rx;
    float ky = BEZIER_CIRCLE_K * ry;

    set_pos(cx+rx, cy);
    plot_cubic_bezier(cx + rx, cy + ky, cx + kx, cy + ry, cx, cy + ry, transform, max_error);
    plot_cubic_bezier(cx - kx, cy + ry, cx - rx, cy + ky, cx - rx, cy, transform, max_error);
    plot_cubic_bezier(cx - rx, cy - ky, cx - kx, cy - ry, cx, cy - ry, transform, max_error);
    plot_cubic_bezier(cx + kx, cy - ry, cx + rx, cy - ky, cx + rx, cy, transform, max_error);
}

static void handle_line(xmlNodePtr node, Matrix transform) {
    float x1 = getattrf(node, "x1");
    float y1 = getattrf(node, "y1");
    float x2 = getattrf(node, "x2");
    float y2 = getattrf(node, "y2");
    add_line(x1, y1, x2, y2, transform);
}

static uint8_t sample_gray_bilinear(const GrayImage *img, double x, double y) {
    /* Sample source image at floating-point pixel coordinates.
     * Coordinates outside the image are treated as white. */
    if (x < -0.5 || y < -0.5 || x > (double)img->width - 0.5 || y > (double)img->height - 0.5)
        return 255;

    int x0 = (int)floor(x);
    int y0 = (int)floor(y);
    int x1 = x0 + 1;
    int y1 = y0 + 1;
    double tx = x - x0;
    double ty = y - y0;

    double p00 = 255, p10 = 255, p01 = 255, p11 = 255;
    if (x0 >= 0 && x0 < (int)img->width && y0 >= 0 && y0 < (int)img->height) p00 = img->pixels[y0 * img->width + x0];
    if (x1 >= 0 && x1 < (int)img->width && y0 >= 0 && y0 < (int)img->height) p10 = img->pixels[y0 * img->width + x1];
    if (x0 >= 0 && x0 < (int)img->width && y1 >= 0 && y1 < (int)img->height) p01 = img->pixels[y1 * img->width + x0];
    if (x1 >= 0 && x1 < (int)img->width && y1 >= 0 && y1 < (int)img->height) p11 = img->pixels[y1 * img->width + x1];

    double v = p00 * (1.0 - tx) * (1.0 - ty)
             + p10 * tx * (1.0 - ty)
             + p01 * (1.0 - tx) * ty
             + p11 * tx * ty;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)(v + 0.5);
}

static void handle_image(xmlNodePtr node, Matrix transform) {
    float x = getattrf(node, "x");
    float y = getattrf(node, "y");
    float w = getattrf(node, "width");
    float h = getattrf(node, "height");
    if (w <= 0.0f || h <= 0.0f) {
        fprintf(stderr, "[la_svg2g] Image: missing/invalid width/height, skipping\n");
        return;
    }

    xmlChar *href = xmlGetProp(node, BAD_CAST "href");
    if (!href) href = xmlGetProp(node, BAD_CAST "xlink:href");
    if (!href) { fprintf(stderr, "[la_svg2g] Image: missing href\n"); return; }
    const char *prefix = "data:image/png;base64,";
    if (strncmp((char*)href, prefix, strlen(prefix)) != 0) {
        fprintf(stderr, "[la_svg2g] Image: unsupported href (expected data:image/png;base64,)\n");
        xmlFree(href);
        return;
    }

    gsize decoded_len;
    guchar *png_data = g_base64_decode((char*)href + strlen(prefix), &decoded_len);
    xmlFree(href);
    if (!png_data) { fprintf(stderr, "[la_svg2g] Image: base64 decode failed\n"); return; }
    RGBAImage *img = png_parse(png_data, decoded_len);
    g_free(png_data);
    if (!img) { fprintf(stderr, "[la_svg2g] Image: PNG parse failed\n"); return; }

    uint32_t src_w = img->width;
    uint32_t src_h = img->height;
    GrayImage *gray = rgba_to_gray(img);
    rgbaimage_free(img);
    img = NULL;
    if (!gray) { fprintf(stderr, "[la_svg2g] Image: grayscale conversion failed\n"); return; }

    float pitch = g_fill_pitch > 0.0f ? g_fill_pitch : 0.1f;

    /* Build a final output-space bitmap before dithering.
     *
     * The SVG image may be rotated/scaled/skewed by arbitrary nested transforms
     * (already composed into `transform`). We want engraving lines to stay
     * horizontal in output coordinates and keep the requested pitch in output
     * units, regardless of that transform.
     *
     * To do this, we rasterize in output space: for every output pixel center we
     * inverse-map back to the image's local (x,y,w,h) rectangle, sample the
     * source image there, then dither/emit the resulting output bitmap. This
     * preserves the transformed image geometry exactly (it uses the composed
     * affine transform both ways) and makes the scanline grid horizontal by
     * construction. The emitted G-code lines are therefore already in output
     * coordinates and must not be transformed again. */
    double cx0, cy0, cx1, cy1, cx2, cy2, cx3, cy3;
    matrix_apply(transform, x,     y,     &cx0, &cy0);
    matrix_apply(transform, x + w, y,     &cx1, &cy1);
    matrix_apply(transform, x + w, y + h, &cx2, &cy2);
    matrix_apply(transform, x,     y + h, &cx3, &cy3);

    double min_x = fmin(fmin(cx0, cx1), fmin(cx2, cx3));
    double max_x = fmax(fmax(cx0, cx1), fmax(cx2, cx3));
    double min_y = fmin(fmin(cy0, cy1), fmin(cy2, cy3));
    double max_y = fmax(fmax(cy0, cy1), fmax(cy2, cy3));

    uint32_t out_w = (uint32_t)ceil((max_x - min_x) / pitch);
    uint32_t out_h = (uint32_t)ceil((max_y - min_y) / pitch);
    if (out_w < 1) out_w = 1;
    if (out_h < 1) out_h = 1;

    Matrix inv;
    if (!matrix_invert(transform, &inv)) {
        fprintf(stderr, "[la_svg2g] Image: singular transform, skipping\n");
        grayimage_free(gray);
        return;
    }

    GrayImage out = {0};
    out.width = out_w;
    out.height = out_h;
    out.pixels = (uint8_t*)malloc((size_t)out_w * (size_t)out_h);
    if (!out.pixels) {
        fprintf(stderr, "[la_svg2g] Image: output buffer allocation failed\n");
        grayimage_free(gray);
        return;
    }

    /* Sample source image into output-space bitmap (inverse mapping). */
    for (uint32_t row = 0; row < out_h; row++) {
        double oy = min_y + ((double)row + 0.5) * (double)pitch;
        for (uint32_t col = 0; col < out_w; col++) {
            double ox = min_x + ((double)col + 0.5) * (double)pitch;
            double lx, ly;
            matrix_apply(inv, ox, oy, &lx, &ly);

            /* Map local image coords to source pixel coords. */
            double sx = ((lx - (double)x) / (double)w) * (double)src_w - 0.5;
            double sy = ((ly - (double)y) / (double)h) * (double)src_h - 0.5;
            out.pixels[row * out_w + col] = sample_gray_bilinear(gray, sx, sy);
        }
    }
    grayimage_free(gray);

    /* Dither the already-transformed output bitmap. */
    if (grayimage_dither_floyd_steinberg(&out, 2) != 0) {
        fprintf(stderr, "[la_svg2g] Image: dithering failed\n");
        free(out.pixels);
        return;
    }

    cur_s = g_image_s;
    cur_f = g_image_f;

    /* Emit horizontal runs in output coordinates. No transform is applied:
     * the bitmap is already in final output space. */
    Matrix identity = matrix_identity();
    for (uint32_t row = 0; row < out_h; row++) {
        double y0 = min_y + ((double)row + 0.5) * (double)pitch;
        uint32_t col = 0;
        while (col < out_w) {
            while (col < out_w && out.pixels[row * out_w + col] >= 128) col++;
            uint32_t start = col;
            while (col < out_w && out.pixels[row * out_w + col] < 128) col++;
            if (col > start) {
                double x0l = min_x + (double)start * (double)pitch;
                double x1l = min_x + (double)col * (double)pitch;
                add_line((float)x0l, (float)y0, (float)x1l, (float)y0, identity);
            }
        }
    }

    fprintf(stderr, "[la_svg2g] Image rasterized: %ux%u px -> %ux%u px output (pitch %.3fmm), %u emitted lines so far\n",
            src_w, src_h, out_w, out_h, pitch, (unsigned)lines_count);
    free(out.pixels);
}
static int node_is_shape(const char *name) {
    return strcmp(name, "rect") == 0 || strcmp(name, "circle") == 0 || strcmp(name, "ellipse") == 0 ||
           strcmp(name, "line") == 0 || strcmp(name, "path") == 0 || strcmp(name, "polyline") == 0 ||
           strcmp(name, "polygon") == 0;
}

static void emit_shape_geometry(xmlNodePtr node, Matrix transform) {
    const char *name = getname(node);
    if (strcmp(name, "rect") == 0) {
        handle_rect(node, transform);
    } else if (strcmp(name, "circle") == 0) {
        handle_circle(node, transform);
    } else if (strcmp(name, "ellipse") == 0) {
        handle_ellipse(node, transform);
    } else if (strcmp(name, "line") == 0) {
        handle_line(node, transform);
    } else if (strcmp(name, "path") == 0) {
        const char *path_data = getpath(node);
        if (*path_data) parse_path_data(path_data, transform, max_error);
    } else if (strcmp(name, "polyline") == 0 || strcmp(name, "polygon") == 0) {
        /* simple polyline/polygon points parsing */
        const char *pts = getattrs(node, "points");
        if (!pts || !*pts) return;
        /* parse pairs */
        const char *p = pts;
        float first_x = 0, first_y = 0;
        int have_first = 0;
        int count = 0;
        while (*p) {
            while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
            if (!*p) break;
            char *e1 = NULL;
            float x = strtof(p, &e1);
            if (e1 == p) break;
            p = e1;
            while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
            if (!*p) break;
            char *e2 = NULL;
            float y = strtof(p, &e2);
            if (e2 == p) break;
            p = e2;
            if (count == 0) {
                set_pos(x, y);
                first_x = x; first_y = y; have_first = 1;
            } else {
                plot_line(x, y, transform);
            }
            count++;
        }
        if (strcmp(name, "polygon") == 0 && have_first && count > 2) {
            plot_line(first_x, first_y, transform);
        }
    }
}

static void emit_polyline_as_lines(const InPoly *poly, float s, float f) {
    if (!poly || poly->count < 2) return;
    cur_s = s;
    cur_f = f;
    for (int i = 0; i + 1 < poly->count; i++) {
        float x0 = poly->pts[i].x;
        float y0 = poly->pts[i].y;
        float x1 = poly->pts[i+1].x;
        float y1 = poly->pts[i+1].y;
        if (fabsf(x0-x1) < 1e-6f && fabsf(y0-y1) < 1e-6f) continue;
        if (lines_count >= lines_cap) {
            lines_cap *= 2;
            lines = realloc(lines, lines_cap * sizeof(Line));
        }
        lines[lines_count++] = (Line){x0, y0, x1, y1, s, f};
    }
    /* close if not closed */
    float x0 = poly->pts[poly->count-1].x;
    float y0 = poly->pts[poly->count-1].y;
    float x1 = poly->pts[0].x;
    float y1 = poly->pts[0].y;
    if (fabsf(x0-x1) > 1e-6f || fabsf(y0-y1) > 1e-6f) {
        if (lines_count >= lines_cap) {
            lines_cap *= 2;
            lines = realloc(lines, lines_cap * sizeof(Line));
        }
        lines[lines_count++] = (Line){x0, y0, x1, y1, s, f};
    }
}


/* Fill offset settings (Clipper2). join_type 0 = miter (see clipper2_wrap.h). */
#define FILL_JOIN_MITER 0
#define FILL_MITER_LIMIT 4.0

static void emit_fill_rings(const InPolySet *polys, float pitch_mm, float s, float f) {
    InPolySet rings;
    inpolyset_init(&rings);
    inset_polygon_set_rings(polys, pitch_mm, FILL_JOIN_MITER, FILL_MITER_LIMIT, &rings);
    for (int j = 0; j < rings.count; j++) {
        emit_polyline_as_lines(&rings.items[j], s, f);
    }
    inpolyset_free(&rings);
}

static void process_shape(xmlNodePtr node, Matrix transform) {
    ShapeStyle ss;
    parse_shape_style(node, &ss);

    const char *name = getname(node);
    /* lines have no fill */
    int can_fill = !(strcmp(name, "line") == 0);
    int has_fill = can_fill && !ss.fill_is_none;
    int stroke_visible = ss.has_stroke && !ss.stroke_is_none;
    int stroke_is_cut = stroke_visible && ss.stroke_is_red;

    /* If nothing to do */
    if (!stroke_visible && !has_fill) return;

    /* Cut: red stroke => cut contour only */
    if (stroke_is_cut) {
        cur_s = g_cut_s;
        cur_f = g_cut_f;
        capture_mode = 0;
        capture_has_poly = 0;
        svg_path_set_move_callback(NULL);
        emit_shape_geometry(node, transform);
        /* no fill for cut strokes */
        return;
    }

    /* Engrave border (non-red stroke) */
    if (stroke_visible && !stroke_is_cut) {
        cur_s = g_engrave_s;
        cur_f = g_engrave_f;
        capture_mode = has_fill ? 1 : 0; /* capture also if we need fill */
        capture_transform = transform;
        if (capture_mode != 0) {
            capture_has_poly = 0;
            inpolyset_init(&capture_polys);
            svg_path_set_move_callback(capture_move);
        } else {
            svg_path_set_move_callback(NULL);
        }
        emit_shape_geometry(node, transform);

        if (has_fill) {
            /* we captured the contour while emitting border */
            svg_path_set_move_callback(NULL);
            /* generate fill rings (all subpaths together so holes subtract) */
            emit_fill_rings(&capture_polys, g_fill_pitch, g_fill_s, g_fill_f);
            inpolyset_free(&capture_polys);
            capture_mode = 0;
            capture_has_poly = 0;
        }
        return;
    }

    /* Fill only (no visible stroke) */
    if (has_fill && !stroke_visible) {
        cur_s = g_fill_s;
        cur_f = g_fill_f;
        capture_mode = 2; /* capture only, no border emission */
        capture_transform = transform;
        capture_has_poly = 0;
        inpolyset_init(&capture_polys);
        svg_path_set_move_callback(capture_move);
        emit_shape_geometry(node, transform);
        svg_path_set_move_callback(NULL);

        /* generate fill rings (all subpaths together so holes subtract) */
        emit_fill_rings(&capture_polys, g_fill_pitch, g_fill_s, g_fill_f);
        inpolyset_free(&capture_polys);
        capture_mode = 0;
        capture_has_poly = 0;
        return;
    }
}

static void walk_tree(xmlNodePtr node, Matrix transform) {
    if (!node) return;
    if (node_has_display_none(node)) return;

    Matrix node_transform = gettransform(node);
    Matrix combined = matrix_multiply(transform, node_transform);
    const char *name = getname(node);

    /* Handle image separately (raster) */
    if (strcmp(name, "image") == 0) {
        handle_image(node, combined);
        return;
    }

    /* Path element (has 'd' attribute) - treat as shape */
    const char *path_data = getpath(node);
    if (*path_data) {
        process_shape(node, combined);
        return;
    }

    if (node_is_shape(name)) {
        process_shape(node, combined);
        return;
    }

    if (strcmp(name, "g") == 0 || strcmp(name, "svg") == 0 || strcmp(name, "a") == 0) {
        for (xmlNodePtr child = node->children; child; child = child->next) {
            if (child->type == XML_ELEMENT_NODE) {
                walk_tree(child, combined);
            }
        }
        return;
    }

    /* Ignore other elements */
}

static void parse_svg(void) {
    lines = malloc(lines_cap * sizeof(Line));

    xmlDocPtr doc = xmlReadFile("-", NULL, XML_PARSE_HUGE); /* stdin, allow large embedded images */
    if (!doc) {
        fprintf(stderr, "[la_svg2g] Failed to parse SVG\n");
        return;
    }

    xmlNodePtr root = xmlDocGetRootElement(doc);
    Matrix identity = {1, 0, 0, 1, 0, 0};
    walk_tree(root, identity);

    xmlFreeDoc(doc);
}

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s [options]\n"
        "  -s <power>        Engrave border laser power (default 100)\n"
        "  -f <feed>         Engrave border feed rate (default 100)\n"
        "  --cut-s <power>   Cut (red stroke) laser power (default: -s)\n"
        "  --cut-f <feed>    Cut (red stroke) feed rate (default: -f)\n"
        "  --fill-s <power>  Fill laser power (default: -s)\n"
        "  --fill-f <feed>   Fill feed rate (default: -f)\n"
        "  --image-s <power> Raster image laser power (default: --fill-s)\n"
        "  --image-f <feed>  Raster image feed rate (default: --fill-f)\n"
        "  --fill-pitch <mm> Fill/raster line pitch in mm (default: 0.1)\n",
        prog);
}

int main(int argc, char *argv[]) {
    max_error = (float)grbl_step_size();

    g_engrave_s = parse_float_arg(argc, argv, "-s", 100.0f);
    g_engrave_f = parse_float_arg(argc, argv, "-f", 100.0f);
    g_cut_s = parse_float_arg(argc, argv, "--cut-s", g_engrave_s);
    g_cut_f = parse_float_arg(argc, argv, "--cut-f", g_engrave_f);
    g_fill_s = parse_float_arg(argc, argv, "--fill-s", g_engrave_s);
    g_fill_f = parse_float_arg(argc, argv, "--fill-f", g_engrave_f);
    g_fill_pitch = parse_float_arg(argc, argv, "--fill-pitch", 0.1f);
    g_image_s = parse_float_arg(argc, argv, "--image-s", g_fill_s);
    g_image_f = parse_float_arg(argc, argv, "--image-f", g_fill_f);

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        }
    }

    fprintf(stderr, "[la_svg2g] Engrave S=%.2f F=%.2f | Cut S=%.2f F=%.2f | Fill S=%.2f F=%.2f | Image S=%.2f F=%.2f | pitch=%.3fmm\n",
            g_engrave_s, g_engrave_f, g_cut_s, g_cut_f, g_fill_s, g_fill_f, g_image_s, g_image_f, g_fill_pitch);

    parse_svg();
    fprintf(stderr, "[la_svg2g] Parsed %d cut lines from the input SVG file.\n", lines_count);

    remove_zero_lines(&lines, &lines_count);
    flip_lines_v(lines, lines_count);
    export_gcode(lines, lines_count);
    free(lines);
    return 0;
}
