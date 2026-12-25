// Native startup splash for Yatsu (Horizon OS).
// See startup_splash.h for the API and integration points.

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <time.h>

#include "startup_splash.h"
#include "startup_splash_bg.h"
#include "startup_splash_font.h"
#include "yatsu/plugin.h"

#define SPLASH_PI 3.14159265358979f

// Screen and layout.  Geometry mirrors loading.tsx at --loader-width = 1280px:
// .large is 40px, .body 20px, .smaller 16px with a 1.5% padding; the source
// art has no 40px font, so the heading uses scale 2 of the 16px console font.
#define SCR_W        1280
#define SCR_H        720
#define PAD          19
#define TITLE_SCALE  2
#define TEXT_ADV     16
#define LOG_LINE_H   18
#define LOG_BOTTOM   656 // last log line bottom (bottom bar starts at 668)
#define BOTTOM_BAR_Y 668 // height 52 = min(max(14, 2vw), 20) + 2.5vw
#define PROGRESS_H   6   // 0.5vw
#define STATUS_Y     676

#define LOG_CAP   64 // ring buffer
#define LOG_LEN   96
#define LOG_SHOWN 32 // (LOG_BOTTOM - 71) / LOG_LINE_H

// Frame pacing at 30 fps (integer deadline: frame N at N*1000/FRAME_FPS ms).
#define FRAME_FPS 30

// Shared watermark geometry: centered near top-right so all three marks
// (rotating cog, circle check, triangle exclamation) share one center and
// radius while remaining recognizable as they bleed off the top/right edges.
#define LOGO_CX 1080.0f
#define LOGO_CY 210.0f
#define LOGO_R  360.0f
// In the source web loader the cog sits under a 40%-opaque overlay, so its net
// contribution is 0.6 * (cog - loader-bg); alpha-blending at 0.6 matches it.
#define LOGO_ALPHA 0.60f

// Cog (SPLASH_LOGO_COG), derived from LOGO_R.
#define COG_R         LOGO_R
#define COG_TEETH     8
#define COG_HOLE_R    (0.34f * LOGO_R)
#define COG_ROOT_R    (0.86f * LOGO_R)
#define COG_PERIOD_MS 12500.0f

// Circle check mark (SPLASH_LOGO_OK), derived from LOGO_R.
#define OK_DISC_R   (0.93f * LOGO_R)
#define OK_STROKE_R (0.088f * LOGO_R)
#define OK_P0_X     (-0.35f * LOGO_R)
#define OK_P0_Y     (0.02f * LOGO_R)
#define OK_P1_X     (-0.08f * LOGO_R)
#define OK_P1_Y     (0.29f * LOGO_R)
#define OK_P2_X     (0.37f * LOGO_R)
#define OK_P2_Y     (-0.22f * LOGO_R)

// Triangle exclamation mark (SPLASH_LOGO_ERR), derived from LOGO_R.
#define ERR_TRI_R    (0.92f * LOGO_R)
#define ERR_CORNER_R (0.14f * LOGO_R)
#define ERR_Y_OFF    (0.14f * LOGO_R)
#define ERR_BAR_TOP  (-0.37f * LOGO_R)
#define ERR_BAR_BOT  (0.11f * LOGO_R)
#define ERR_BAR_R    (0.086f * LOGO_R)
#define ERR_DOT_Y    (0.39f * LOGO_R)
#define ERR_DOT_R    (0.094f * LOGO_R)

#define RGBA_PACK(r, g, b) \
    ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) | 0xff000000u)

// Palette.  The loader art is Webleste's (celeste-wasm, see
// plugins/splash/tools/gen_splash_assets.py) composited over --loader-bg = #AC9CD1.
// The main canvas uses dark ink over the lavender backdrop, while the dark
// rgba(4,0,1,0.6) bottom bar uses light ink and a white progress bar.
#define C_BG \
    RGBA_PACK(0xB8, 0xAA, 0xD8) // flat fallback matching post-composite splash_bg_rgb
#define C_FG       RGBA_PACK(0x2A, 0x20, 0x40) // title
#define C_LOG      RGBA_PACK(0x45, 0x3A, 0x52) // clock and log lines
#define C_LOGO     RGBA_PACK(0xD8, 0xD0, 0xE9) // cog and result watermarks
#define C_BAR      RGBA_PACK(4, 0, 1)          // bottom bar backdrop, blended at 0.6
#define C_BAR_FG   RGBA_PACK(0xF5, 0xF2, 0xFC) // bottom bar status text and counter
#define C_BAR_DIM  RGBA_PACK(0xB8, 0xAD, 0xCF) // "/" separator in bottom bar counter
#define C_PROGRESS RGBA_PACK(0xFF, 0xFF, 0xFF) // bottom progress bar fill

// -- shared state ------------------------------------------------------------

typedef enum {
    SPLASH_LOGO_COG = 0,
    SPLASH_LOGO_OK  = 1,
    SPLASH_LOGO_ERR = 2,
} splash_logo_t;

typedef struct {
    char flavor[48];
    char title[64];
    char status[96 + 16];
    char logs[LOG_CAP][LOG_LEN];
    int log_head;
    int log_count;
    int items_done;
    int items_total;
    float progress; // < 0 = indeterminate
    bool custom_status;
    splash_logo_t logo;
} splash_state_t;

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static splash_state_t s_state;

static atomic_bool s_begun;
static atomic_bool s_ready;    // setup finished (success or failure)
static atomic_bool s_failed;   // setup failed
static atomic_bool s_stop;
static atomic_bool s_released; // framebuffer closed / thread done
static atomic_bool s_active;
static pthread_t s_thread;

static void state_defaults(const char* flavor)
{
    const char* name = (flavor && flavor[0]) ? flavor : "Yatsu";
    snprintf(s_state.flavor, sizeof(s_state.flavor), "%s", name);
    snprintf(s_state.title, sizeof(s_state.title), "Starting %s...", name);
    snprintf(s_state.status, sizeof(s_state.status), "Initializing %s", name);
    s_state.log_head      = 0;
    s_state.log_count     = 0;
    s_state.items_done    = 0;
    s_state.items_total   = 0; // counter hidden until #progress/#finish arrives
    s_state.progress      = -1.0f;
    s_state.custom_status = false;
    s_state.logo          = SPLASH_LOGO_COG;
}

// -- drawing helpers ---------------------------------------------------------

static void
fill_rect(uint32_t* px, int stride, int x, int y, int w, int h, uint32_t color)
{
    if (x < 0) {
        w += x;
        x  = 0;
    }
    if (y < 0) {
        h += y;
        y  = 0;
    }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        uint32_t* row = px + (size_t)(y + j) * stride + x;
        for (int i = 0; i < w; i++) row[i] = color;
    }
}

static void
blend_rect(uint32_t* px, int stride, int x, int y, int w, int h, uint32_t color, float a)
{
    if (x < 0) {
        w += x;
        x  = 0;
    }
    if (y < 0) {
        h += y;
        y  = 0;
    }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    int n = (int)(a * 256.0f);
    if (n <= 0) return;
    if (n > 256) n = 256;
    for (int j = 0; j < h; j++) {
        uint32_t* row = px + (size_t)(y + j) * stride + x;
        for (int i = 0; i < w; i++) {
            uint32_t dst = row[i];
            int dr = dst & 0xff, dg = (dst >> 8) & 0xff, db = (dst >> 16) & 0xff;
            int sr = color & 0xff, sg = (color >> 8) & 0xff, sb = (color >> 16) & 0xff;
            row[i] = RGBA_PACK(
                dr + (((sr - dr) * n) >> 8),
                dg + (((sg - dg) * n) >> 8),
                db + (((sb - db) * n) >> 8)
            );
        }
    }
}

// Alpha-blended pixel (dst stays opaque RGBA8888).
static uint32_t blend_px(uint32_t dst, uint32_t color, int n)
{
    int dr = dst & 0xff, dg = (dst >> 8) & 0xff, db = (dst >> 16) & 0xff;
    int sr = color & 0xff, sg = (color >> 8) & 0xff, sb = (color >> 16) & 0xff;
    return RGBA_PACK(
        dr + (((sr - dr) * n) >> 8),
        dg + (((sg - dg) * n) >> 8),
        db + (((sb - db) * n) >> 8)
    );
}

static float smoothstep01(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static void draw_text(
    uint32_t* px, int stride, int x, int y, int scale, uint32_t color, const char* s,
    int clip_x
)
{
    if (!s) return;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch >= 0x20 && ch < SPLASH_FONT_GLYPHS) {
            const unsigned short* glyph = &splash_font16x16[ch * 16];
            for (int row = 0; row < 16; row++) {
                unsigned short bits = glyph[row];
                if (!bits) continue;
                int py = y + row * scale;
                if (py >= SCR_H) break;
                for (int col = 0; col < 16; col++) {
                    if (bits & (1u << (15 - col)))
                        fill_rect(px, stride, x + col * scale, py, scale, scale, color);
                }
            }
        }
        x += TEXT_ADV * scale;
        if (x >= clip_x) break;
    }
}

static int text_width(const char* s, int scale)
{
    return s ? (int)strlen(s) * TEXT_ADV * scale : 0;
}

// -- frame -------------------------------------------------------------------

static void build_background(uint32_t* dst)
{
    const unsigned char* s = splash_bg_rgb;
    for (int y = 0; y < SCR_H; y++) {
        float v  = ((float)y + 0.5f) * SPLASH_BG_H / SCR_H - 0.5f;
        int v0   = (int)floorf(v);
        float fv = v - (float)v0;
        int v1   = v0 + 1;
        if (v0 < 0) v0 = 0;
        if (v1 < 0) v1 = 0;
        if (v0 > SPLASH_BG_H - 1) v0 = SPLASH_BG_H - 1;
        if (v1 > SPLASH_BG_H - 1) v1 = SPLASH_BG_H - 1;
        for (int x = 0; x < SCR_W; x++) {
            float u  = ((float)x + 0.5f) * SPLASH_BG_W / SCR_W - 0.5f;
            int u0   = (int)floorf(u);
            float fu = u - (float)u0;
            int u1   = u0 + 1;
            if (u0 < 0) u0 = 0;
            if (u1 < 0) u1 = 0;
            if (u0 > SPLASH_BG_W - 1) u0 = SPLASH_BG_W - 1;
            if (u1 > SPLASH_BG_W - 1) u1 = SPLASH_BG_W - 1;

            const unsigned char* p00 = s + ((size_t)v0 * SPLASH_BG_W + u0) * 3;
            const unsigned char* p10 = s + ((size_t)v0 * SPLASH_BG_W + u1) * 3;
            const unsigned char* p01 = s + ((size_t)v1 * SPLASH_BG_W + u0) * 3;
            const unsigned char* p11 = s + ((size_t)v1 * SPLASH_BG_W + u1) * 3;
            int out[3];
            for (int c = 0; c < 3; c++) {
                float top = p00[c] + (p10[c] - p00[c]) * fu;
                float bot = p01[c] + (p11[c] - p01[c]) * fu;
                out[c]    = (int)(top + (bot - top) * fv + 0.5f);
            }
            dst[(size_t)y * SCR_W + x] = RGBA_PACK(out[0], out[1], out[2]);
        }
    }
}

// Shared coverage-map bounds for all three watermarks.
#define LOGO_MAP_HALF ((int)(LOGO_R + 4.0f))
#define LOGO_MAP_DIM  (LOGO_MAP_HALF * 2 + 1)

static uint8_t* s_cog_cov;

static void cog_coverage_build(void)
{
    s_cog_cov = malloc((size_t)LOGO_MAP_DIM * LOGO_MAP_DIM);
    if (s_cog_cov == NULL) return;
    memset(s_cog_cov, 0, (size_t)LOGO_MAP_DIM * LOGO_MAP_DIM);

    const float outer2 = (COG_R + 2.0f) * (COG_R + 2.0f);
    const float teeth  = (float)COG_TEETH;

    for (int my = 0; my < LOGO_MAP_DIM; my++) {
        float dy = (float)(my - LOGO_MAP_HALF) + 0.5f;
        for (int mx = 0; mx < LOGO_MAP_DIM; mx++) {
            float dx = (float)(mx - LOGO_MAP_HALF) + 0.5f;
            float d2 = dx * dx + dy * dy;
            if (d2 > outer2) continue;
            float d = sqrtf(d2);
            if (d < COG_HOLE_R - 2.0f) continue;

            // Tooth profile around the ring: raised over 55% of each cycle with
            // a small angular feather (the browser blurs the icon by 8px).
            float cyc     = atan2f(dy, dx) * teeth / (2.0f * SPLASH_PI);
            cyc          -= floorf(cyc);
            float tooth_f = 1.0f - smoothstep01(0.52f, 0.58f, cyc);
            float ro      = COG_ROOT_R + (COG_R - COG_ROOT_R) * tooth_f;

            float cov = (1.0f - smoothstep01(ro - 1.0f, ro + 2.0f, d)) *
                        smoothstep01(COG_HOLE_R - 2.0f, COG_HOLE_R + 1.0f, d);
            if (cov <= 0.004f) continue;
            int n = (int)(cov * LOGO_ALPHA * 256.0f);
            if (n > 255) n = 255;
            if (n > 0) s_cog_cov[(size_t)my * LOGO_MAP_DIM + mx] = (uint8_t)n;
        }
    }
}

static void draw_cog(uint32_t* px, int stride, float rot)
{
    if (s_cog_cov == NULL) cog_coverage_build();
    if (s_cog_cov == NULL) return;

    int x0 = (int)(LOGO_CX - LOGO_MAP_HALF);
    int x1 = (int)(LOGO_CX + LOGO_MAP_HALF);
    int y0 = (int)(LOGO_CY - LOGO_MAP_HALF);
    int y1 = (int)(LOGO_CY + LOGO_MAP_HALF);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCR_W - 1) x1 = SCR_W - 1;
    if (y1 > SCR_H - 1) y1 = SCR_H - 1;

    // Rotate lookup by +rot (with y growing downwards, teeth rotate counter-clockwise).
    float cs = cosf(rot), sn = sinf(rot);

    for (int y = y0; y <= y1; y++) {
        float dy      = ((float)y + 0.5f) - LOGO_CY;
        uint32_t* row = px + (size_t)y * stride;
        for (int x = x0; x <= x1; x++) {
            float dx = ((float)x + 0.5f) - LOGO_CX;
            int mx   = (int)(dx * cs - dy * sn + (float)LOGO_MAP_HALF);
            int my   = (int)(dx * sn + dy * cs + (float)LOGO_MAP_HALF);
            if (mx < 0 || my < 0 || mx >= LOGO_MAP_DIM || my >= LOGO_MAP_DIM) continue;
            int n = s_cog_cov[(size_t)my * LOGO_MAP_DIM + mx];
            if (n != 0) row[x] = blend_px(row[x], C_LOGO, n);
        }
    }
}

static uint8_t* s_logo_ok_cov;
static uint8_t* s_logo_err_cov;

static float sd_segment(float px, float py, float ax, float ay, float bx, float by)
{
    float vx   = bx - ax;
    float vy   = by - ay;
    float wx   = px - ax;
    float wy   = py - ay;
    float len2 = vx * vx + vy * vy;
    float t    = (len2 > 0.0f) ? (wx * vx + wy * vy) / len2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float cx = ax + t * vx - px;
    float cy = ay + t * vy - py;
    return sqrtf(cx * cx + cy * cy);
}

static uint8_t* result_logo_build(splash_logo_t logo)
{
    uint8_t* map = malloc((size_t)LOGO_MAP_DIM * LOGO_MAP_DIM);
    if (map == NULL) return NULL;
    memset(map, 0, (size_t)LOGO_MAP_DIM * LOGO_MAP_DIM);

    for (int my = 0; my < LOGO_MAP_DIM; my++) {
        float dy = (float)(my - LOGO_MAP_HALF) + 0.5f;
        for (int mx = 0; mx < LOGO_MAP_DIM; mx++) {
            float dx = (float)(mx - LOGO_MAP_HALF) + 0.5f;
            float d_outer, d_cut;
            if (logo == SPLASH_LOGO_OK) {
                d_outer  = sqrtf(dx * dx + dy * dy) - OK_DISC_R;
                float d1 = sd_segment(dx, dy, OK_P0_X, OK_P0_Y, OK_P1_X, OK_P1_Y);
                float d2 = sd_segment(dx, dy, OK_P1_X, OK_P1_Y, OK_P2_X, OK_P2_Y);
                d_cut    = fminf(d1, d2) - OK_STROKE_R;
            } else {
                const float v0x = 0.0f, v0y = ERR_Y_OFF - ERR_TRI_R;
                const float v1x = 0.8660254f * ERR_TRI_R;
                const float v1y = ERR_Y_OFF + 0.5f * ERR_TRI_R;
                const float v2x = -0.8660254f * ERR_TRI_R;
                const float v2y = ERR_Y_OFF + 0.5f * ERR_TRI_R;
                float h0    = (dx - v0x) * (v1y - v0y) - (dy - v0y) * (v1x - v0x);
                float h1    = (dx - v1x) * (v2y - v1y) - (dy - v1y) * (v2x - v1x);
                float h2    = (dx - v2x) * (v0y - v2y) - (dy - v2y) * (v0x - v2x);
                float d0    = sd_segment(dx, dy, v0x, v0y, v1x, v1y);
                float d1    = sd_segment(dx, dy, v1x, v1y, v2x, v2y);
                float d2    = sd_segment(dx, dy, v2x, v2y, v0x, v0y);
                float ud    = fminf(d0, fminf(d1, d2));
                bool inside = (h0 <= 0.0f && h1 <= 0.0f && h2 <= 0.0f);
                d_outer     = (inside ? -ud : ud) - ERR_CORNER_R;

                float d_bar =
                    sd_segment(dx, dy, 0.0f, ERR_BAR_TOP, 0.0f, ERR_BAR_BOT) - ERR_BAR_R;
                float d_dot =
                    sqrtf(dx * dx + (dy - ERR_DOT_Y) * (dy - ERR_DOT_Y)) - ERR_DOT_R;
                d_cut = fminf(d_bar, d_dot);
            }

            float cov_outer = 1.0f - smoothstep01(-1.0f, 1.5f, d_outer);
            if (cov_outer <= 0.004f) continue;
            float cov_cut = 1.0f - smoothstep01(-1.5f, 1.0f, d_cut);
            float cov     = cov_outer * (1.0f - cov_cut);
            if (cov <= 0.004f) continue;
            int n = (int)(cov * LOGO_ALPHA * 256.0f);
            if (n > 255) n = 255;
            if (n > 0) map[(size_t)my * LOGO_MAP_DIM + mx] = (uint8_t)n;
        }
    }
    return map;
}

static void draw_result_logo(uint32_t* px, int stride, splash_logo_t logo)
{
    uint8_t** slot = (logo == SPLASH_LOGO_OK) ? &s_logo_ok_cov : &s_logo_err_cov;
    if (*slot == NULL) *slot = result_logo_build(logo);
    const uint8_t* map = *slot;
    if (map == NULL) return;

    int ox = (int)LOGO_CX - LOGO_MAP_HALF;
    int oy = (int)LOGO_CY - LOGO_MAP_HALF;
    int x0 = ox < 0 ? 0 : ox;
    int y0 = oy < 0 ? 0 : oy;
    int x1 = ox + LOGO_MAP_DIM;
    int y1 = oy + LOGO_MAP_DIM;
    if (x1 > SCR_W) x1 = SCR_W;
    if (y1 > SCR_H) y1 = SCR_H;

    for (int y = y0; y < y1; y++) {
        const uint8_t* src = map + (size_t)(y - oy) * LOGO_MAP_DIM + (x0 - ox);
        uint32_t* row      = px + (size_t)y * stride + x0;
        for (int i = 0; i < x1 - x0; i++) {
            if (src[i] != 0) row[i] = blend_px(row[i], C_LOGO, src[i]);
        }
    }
}

typedef struct {
    char title[64];
    char status[112];
    int items_done;
    int items_total;
    float progress;
    splash_logo_t logo;
    int nlogs;
    char logs[LOG_SHOWN][LOG_LEN];
} splash_snapshot_t;

static void state_snapshot(splash_snapshot_t* out)
{
    pthread_mutex_lock(&s_lock);
    memcpy(out->title, s_state.title, sizeof(out->title));
    memcpy(out->status, s_state.status, sizeof(out->status));
    out->items_done  = s_state.items_done;
    out->items_total = s_state.items_total;
    out->progress    = s_state.progress;
    out->logo        = s_state.logo;
    int n            = s_state.log_count;
    if (n > LOG_SHOWN) n = LOG_SHOWN;
    out->nlogs = n;
    int start  = (s_state.log_head - n + LOG_CAP) % LOG_CAP;
    for (int i = 0; i < n; i++) {
        memcpy(out->logs[i], s_state.logs[(start + i) % LOG_CAP], LOG_LEN);
        out->logs[i][LOG_LEN - 1] = 0;
    }
    pthread_mutex_unlock(&s_lock);
}

// Live clock for the banner's right-hand side. The log panel strips leading
// "(dd/mm/yyyy hh:mm:ss) " timestamps (see skip_log_timestamp), so the current
// wall-clock time is shown once in the same format.
static void draw_clock(uint32_t* px, int stride)
{
    static char cached[32];
    static time_t cached_at;

    time_t now = time(NULL);
    if (now != cached_at) {
        struct tm tmv;
        if (localtime_r(&now, &tmv) != NULL &&
            strftime(cached, sizeof(cached), "%d/%m/%Y %H:%M:%S", &tmv) > 0)
            cached_at = now;
    }
    if (cached[0] == '\0') return;

    int w = text_width(cached, 1);
    // Vertically centred on the two-row title.
    draw_text(
        px, stride, SCR_W - PAD - w, PAD + TEXT_ADV / 2, 1, C_LOG, cached, SCR_W - PAD
    );
}

static void draw_frame(
    uint32_t* px, int stride, const uint32_t* bg, uint64_t ms, const splash_snapshot_t* st
)
{
    // 1. background (pre-composited Webleste loader artwork)
    if (bg) {
        for (int y = 0; y < SCR_H; y++)
            memcpy(
                px + (size_t)y * stride, bg + (size_t)y * SCR_W, SCR_W * sizeof(uint32_t)
            );
    } else {
        for (int y = 0; y < SCR_H; y++) {
            uint32_t* row = px + (size_t)y * stride;
            for (int x = 0; x < SCR_W; x++) row[x] = C_BG;
        }
    }

    if (st->logo == SPLASH_LOGO_COG) {
        float rot = (float)((double)(ms % (uint64_t)COG_PERIOD_MS) /
                            (double)COG_PERIOD_MS) *
                    2.0f * SPLASH_PI;
        draw_cog(px, stride, rot);
    } else {
        draw_result_logo(px, stride, st->logo);
    }

    draw_text(px, stride, PAD, PAD, TITLE_SCALE, C_FG, st->title, SCR_W - PAD);
    draw_clock(px, stride);

    // 4. log tail, bottom-aligned in the log area
    {
        int clip_x = SCR_W - PAD;
        for (int i = 0; i < st->nlogs; i++) {
            int y = LOG_BOTTOM - (st->nlogs - i) * LOG_LINE_H;
            if (y < PAD + 32 + 8) break;
            draw_text(px, stride, PAD, y, 1, C_LOG, st->logs[i], clip_x);
        }
    }

    // 5. bottom bar (rgba(4,0,1,0.6) + blur in the browser)
    blend_rect(px, stride, 0, BOTTOM_BAR_Y, SCR_W, SCR_H - BOTTOM_BAR_Y, C_BAR, 0.6f);

    // 6. status text and progress counter over the bar
    {
        char num[16], den[16];
        snprintf(num, sizeof(num), "%d", st->items_done);
        snprintf(den, sizeof(den), "%d", st->items_total);
        int num_w     = text_width(num, 1);
        int counter_w = (st->items_total > 0) ? num_w + TEXT_ADV + text_width(den, 1) : 0;
        int x         = SCR_W - PAD - counter_w;
        draw_text(px, stride, PAD, STATUS_Y, 1, C_BAR_FG, st->status, x - 12);
        if (st->items_total > 0) {
            draw_text(px, stride, x, STATUS_Y, 1, C_BAR_FG, num, SCR_W);
            draw_text(px, stride, x + num_w, STATUS_Y, 1, C_BAR_DIM, "/", SCR_W);
            draw_text(
                px, stride, x + num_w + TEXT_ADV, STATUS_Y, 1, C_BAR_FG, den, SCR_W
            );
        }
    }

    // 7. progress bar along the bottom edge (6 px tall)
    if (st->progress >= 0.0f) {
        float p = st->progress;
        if (p > 1.0f) p = 1.0f;
        int w = (int)(p * (float)SCR_W + 0.5f);
        fill_rect(px, stride, 0, SCR_H - PROGRESS_H, w, PROGRESS_H, C_PROGRESS);
    } else {
        // indeterminate: 1s cycle, cubic-bezier(0.2,0.15,0.5,0.95) approximated
        // by a scaleX 0 -> 0.4 over 0..40%, then translateX 0 -> 100%.
        float t = (float)((double)(ms % 1000) / 1000.0);
        float origin, scale;
        if (t < 0.4f) {
            float u = t / 0.4f;
            origin  = 0.0f;
            scale   = 0.4f * u * u; // scaleX 0 -> 0.4
        } else {
            float s = (t - 0.4f) / 0.6f;
            origin  = s;               // translateX 0 -> 100%
            scale   = 0.4f + 0.1f * s; // scaleX 0.4 -> 0.5
        }
        int x = (int)(origin * (float)SCR_W);
        int w = (int)(scale * (float)SCR_W);
        fill_rect(px, stride, x, SCR_H - PROGRESS_H, w, PROGRESS_H, C_PROGRESS);
    }
}

// -- Horizon display and timing ----------------------------------------------

#define SPLASH_NUM_FRAMEBUFFERS 2
#define SPLASH_THREAD_STACK     (256u * 1024u)
#define SPLASH_READY_TIMEOUT_MS 2000u

static Framebuffer s_fb;
static bool s_fb_created;

static bool splash_display_open(void)
{
    NWindow* win = nwindowGetDefault();
    Result rc    = nwindowSetDimensions(win, SCR_W, SCR_H);
    if (R_FAILED(rc)) {
        yatsu_logf("splash: nwindowSetDimensions failed: 0x%x\n", rc);
        return false;
    }

    u32 w = SCR_W, h = SCR_H;
    rc = nwindowGetDimensions(win, &w, &h);
    if (R_FAILED(rc) || w == 0 || h == 0) {
        w = SCR_W;
        h = SCR_H;
    }

    rc = framebufferCreate(
        &s_fb, win, w, h, PIXEL_FORMAT_RGBA_8888, SPLASH_NUM_FRAMEBUFFERS
    );
    s_fb_created = R_SUCCEEDED(rc);
    if (R_SUCCEEDED(rc)) rc = framebufferMakeLinear(&s_fb);
    if (R_FAILED(rc)) {
        if (s_fb_created) framebufferClose(&s_fb);
        s_fb_created = false;
        yatsu_logf("splash: display init failed: 0x%x\n", rc);
        return false;
    }
    return true;
}

static void splash_display_close(void)
{
    if (s_fb_created) {
        framebufferClose(&s_fb);
        s_fb_created = false;
    }
}

static uint64_t splash_now_ms(void)
{
    static uint64_t s_freq;
    static uint64_t s_epoch;
    if (s_freq == 0) {
        s_freq  = armGetSystemTickFreq();
        s_epoch = armGetSystemTick();
    }
    if (s_freq == 0) return 0;
    return (armGetSystemTick() - s_epoch) * 1000 / s_freq;
}

static void splash_sleep_ms(unsigned ms) { svcSleepThread((uint64_t)ms * 1000000ULL); }

// -- splash thread -----------------------------------------------------------

static void* splash_thread(void* arg)
{
    (void)arg;

    yatsu_logf("splash: acquiring display\n");
    if (!splash_display_open()) {
        atomic_store(&s_failed, true);
        atomic_store(&s_ready, true);
        atomic_store(&s_released, true);
        return NULL;
    }

    uint32_t* bg = malloc((size_t)SCR_W * SCR_H * sizeof(uint32_t));
    if (bg) build_background(bg);
    else yatsu_logf("splash: background allocation failed; using flat colour\n");

    yatsu_logf("splash: display up\n");
    atomic_store(&s_ready, true);

    uint64_t t0    = splash_now_ms();
    uint64_t frame = 0;

    while (!atomic_load(&s_stop)) {
        uint64_t ms = splash_now_ms() - t0;

        splash_snapshot_t snapshot;
        state_snapshot(&snapshot);

        uint32_t stride_bytes = 0;
        uint32_t* px          = (uint32_t*)framebufferBegin(&s_fb, &stride_bytes);
        if (px) {
            draw_frame(px, (int)(stride_bytes / 4), bg, ms, &snapshot);
            framebufferEnd(&s_fb);
        }

        // Pace to FRAME_FPS, staying responsive to startup_splash_end().
        frame++;
        uint64_t due = frame * 1000 / FRAME_FPS;
        for (;;) {
            if (atomic_load(&s_stop)) break;
            uint64_t now = splash_now_ms() - t0;
            if (now >= due) break;
            // Sleep in <= 8 ms chunks so startup_splash_end() wakes promptly.
            uint64_t remaining = due - now;
            splash_sleep_ms((unsigned)(remaining > 8 ? 8 : remaining));
        }
    }

    free(s_cog_cov);
    s_cog_cov = NULL;
    free(s_logo_ok_cov);
    s_logo_ok_cov = NULL;
    free(s_logo_err_cov);
    s_logo_err_cov = NULL;
    free(bg);
    splash_display_close();
    yatsu_logf("splash: display released\n");
    atomic_store(&s_released, true);
    return NULL;
}

// -- public API --------------------------------------------------------------

bool startup_splash_begin(const char* flavor)
{
    if (atomic_load(&s_begun)) return atomic_load(&s_active);
    atomic_store(&s_begun, true);

    pthread_mutex_lock(&s_lock);
    state_defaults(flavor);
    pthread_mutex_unlock(&s_lock);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, SPLASH_THREAD_STACK);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&s_thread, &attr, splash_thread, NULL);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        yatsu_logf("splash: thread create failed (%d)\n", rc);
        atomic_store(&s_ready, true);
        atomic_store(&s_failed, true);
        atomic_store(&s_released, true);
        return false;
    }

    for (unsigned i = 0; i < SPLASH_READY_TIMEOUT_MS && !atomic_load(&s_ready); i++)
        splash_sleep_ms(1);
    if (!atomic_load(&s_ready)) {
        yatsu_logf("splash: display setup did not complete; continuing without splash\n");
        return false;
    }

    atomic_store(&s_active, !atomic_load(&s_failed));
    return atomic_load(&s_active);
}

void startup_splash_end(void)
{
    if (!atomic_load(&s_begun) || atomic_load(&s_released)) return;
    atomic_store(&s_stop, true);

    // Block unconditionally until splash_thread completes splash_display_close();
    // handing off NWindow while buffers remain queued races Vulkan swapchain creation.
    uint64_t t0 = splash_now_ms();
    bool warned = false;
    while (!atomic_load(&s_released)) {
        if (!warned && splash_now_ms() - t0 > 2000) {
            yatsu_logf("splash: still waiting for display release (compositor stall?)\n");
            warned = true;
        }
        splash_sleep_ms(1);
    }
    atomic_store(&s_active, false);
}

bool startup_splash_active(void)
{
    return atomic_load(&s_active) && !atomic_load(&s_stop);
}

static void startup_splash_set_status(const char* text)
{
    pthread_mutex_lock(&s_lock);
    snprintf(s_state.status, sizeof(s_state.status), "%s", text ? text : "");
    s_state.custom_status = (text != NULL && text[0] != '\0');
    pthread_mutex_unlock(&s_lock);
}

static void startup_splash_set_progress(int done, int total, const char* label)
{
    pthread_mutex_lock(&s_lock);
    s_state.items_done  = done;
    s_state.items_total = total;
    if (total > 0) {
        float p          = (float)done / (float)total;
        s_state.progress = p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
        if (label && label[0]) {
            snprintf(s_state.status, sizeof(s_state.status), "Loading %s", label);
            s_state.custom_status = false;
        }
    } else {
        s_state.progress = -1.0f;
    }
    pthread_mutex_unlock(&s_lock);
}

// Drop leading "(dd/mm/yyyy hh:mm:ss) " timestamps from splash lines since the
// banner already displays the wall-clock time; log files retain the original text.
static const char* skip_log_timestamp(const char* line)
{
    if (line[0] != '(') return line;

    static const char separators[] = { '/', '/', ' ', ':', ':' };
    const char* c                  = line + 1;
    for (int field = 0; field < 6; field++) {
        int digits = 0;
        while (*c >= '0' && *c <= '9') {
            c++;
            digits++;
        }
        if (digits == 0) return line;
        if (field == 5) {
            if (*c != ')') return line;
            c++;
            break;
        }
        if (*c != separators[field]) return line;
        c++;
    }

    while (*c == ' ') c++;
    return c;
}

void startup_splash_log(const char* line)
{
    if (!line || !startup_splash_active()) return;

    // Strip ANSI SGR/OSC escape sequences so the splash panel shows plain text.
    char clean[LOG_LEN * 2];
    size_t out = 0;
    for (size_t i = 0; line[i] != '\0' && out < sizeof(clean) - 1; i++) {
        if (line[i] == 0x1b) {
            char intro = line[i + 1];
            if (intro == '[') {
                // CSI: skip the introducer, then parameters/intermediates up to
                // the final byte (0x40..0x7e), which the loop's i++ consumes.
                i += 2;
                while (line[i] != '\0' && !(line[i] >= 0x40 && line[i] <= 0x7e)) i++;
                if (line[i] == '\0') break;
            } else if (intro == ']') {
                // OSC: up to BEL or ESC \ .
                i += 2;
                while (line[i] != '\0' && line[i] != 0x07 && line[i] != 0x1b) i++;
                if (line[i] == '\0') break;
                if (line[i] == 0x1b) i++; // the '\' is consumed by the loop's i++
            }
            // Lone ESC (or the tail of the sequence): dropped either way.
            continue;
        }
        clean[out++] = line[i];
    }
    clean[out] = '\0';

    line       = skip_log_timestamp(clean);
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
    pthread_mutex_lock(&s_lock);
    char* slot = s_state.logs[s_state.log_head];
    if (len >= LOG_LEN) len = LOG_LEN - 1;
    memcpy(slot, line, len);
    slot[len]        = 0;
    s_state.log_head = (s_state.log_head + 1) % LOG_CAP;
    if (s_state.log_count < LOG_CAP) s_state.log_count++;
    pthread_mutex_unlock(&s_lock);
}

// Splits a ";"-separated splash control payload. Returns the number of fields stored.
static int split_fields(const char* s, char fields[][LOG_LEN], int max)
{
    int n = 0;
    while (s && *s && n < max) {
        if (*s == ';') {
            s++;
            continue;
        }
        const char* end = strchr(s, ';');
        size_t len      = end ? (size_t)(end - s) : strlen(s);
        if (len >= LOG_LEN) len = LOG_LEN - 1;
        memcpy(fields[n], s, len);
        fields[n][len] = 0;
        n++;
        if (!end) break;
        s = end + 1;
    }
    return n;
}

void startup_splash_message(const char* message)
{
    if (!message || !startup_splash_active()) return;
    if (strncmp(message, "#progress", 9) == 0) {
        char fields[3][LOG_LEN] = { { 0 } };
        if (split_fields(message + 9, fields, 3) >= 2)
            startup_splash_set_progress(atoi(fields[0]), atoi(fields[1]), fields[2]);
    } else if (strncmp(message, "#finish", 7) == 0) {
        char fields[2][LOG_LEN] = { { 0 } };
        if (split_fields(message + 7, fields, 2) >= 1) {
            int total = atoi(fields[0]);
            pthread_mutex_lock(&s_lock);
            s_state.items_done  = total;
            s_state.items_total = total;
            s_state.progress    = -1.0f;
            if (fields[1][0]) {
                snprintf(s_state.status, sizeof(s_state.status), "%s", fields[1]);
                s_state.custom_status = true;
            }
            pthread_mutex_unlock(&s_lock);
        }
    } else if (strncmp(message, "#status", 7) == 0) {
        startup_splash_set_status(message + 7);
    } else {
        startup_splash_log(message);
    }
}

void startup_splash_present_exit(int exit_code)
{
    if (!startup_splash_active()) return;

    pthread_mutex_lock(&s_lock);
    char prev_status[sizeof(s_state.status)];
    memcpy(prev_status, s_state.status, sizeof(prev_status));
    prev_status[sizeof(prev_status) - 1] = '\0';
    bool had_custom                      = s_state.custom_status && prev_status[0] != '\0';

    if (exit_code == 0) {
        s_state.logo = SPLASH_LOGO_OK;
        snprintf(s_state.title, sizeof(s_state.title), "%s complete", s_state.flavor);
        if (s_state.items_total > 0) s_state.items_done = s_state.items_total;
        s_state.progress = 1.0f;
        if (had_custom) {
            if (strstr(prev_status, "press ") == NULL)
                snprintf(
                    s_state.status, sizeof(s_state.status),
                    "%s - press + to exit", prev_status
                );
        } else {
            snprintf(
                s_state.status, sizeof(s_state.status),
                "Completed - press + to exit"
            );
        }
    } else {
        s_state.logo = SPLASH_LOGO_ERR;
        snprintf(s_state.title, sizeof(s_state.title), "%s failed", s_state.flavor);
        if (s_state.progress < 0.0f) s_state.progress = 0.0f;
        if (had_custom) {
            if (strstr(prev_status, "press ") == NULL)
                snprintf(
                    s_state.status, sizeof(s_state.status),
                    "%s (code %d) - press + to quit", prev_status, exit_code
                );
        } else {
            snprintf(
                s_state.status, sizeof(s_state.status),
                "Exited with code %d - press + to quit", exit_code
            );
        }
    }
    pthread_mutex_unlock(&s_lock);

    const char* no_wait = getenv("YATSU_SPLASH_NO_WAIT");
    if (no_wait && strcmp(no_wait, "1") == 0) {
        splash_sleep_ms(40);
        return;
    }

    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeAny(&pad);
    const uint64_t exit_mask = HidNpadButton_Plus;

    padUpdate(&pad);
    while (appletMainLoop() && startup_splash_active()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & exit_mask) break;
        splash_sleep_ms(16);
    }
}
