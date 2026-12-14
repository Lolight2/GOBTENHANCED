/* GoBtRestart portable core - see include/gbr_core.h. */
#include "gbr_core.h"
#include "gbk_core.h"
#include "fingerprint.h"
#define GBR_IMP_CAP_BASE 0x88259A00u

/* ------------------------------------------------------------------ text */
static char lc(char ch)
{
    return (ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
}

static int is_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

/* case-insensitive compare of s[0..n) with a NUL-terminated lower-case word */
static int word_eq(const char *s, size_t n, const char *w)
{
    size_t i;
    for (i = 0; i < n; ++i)
        if (w[i] == '\0' || lc(s[i]) != w[i]) return 0;
    return w[n] == '\0';
}

int gbr_storage_from_args(const char *path, size_t args)
{
    static const char suffix[] = "0:/seplugins/gobt/gobt.prx";
    if (!path || args != sizeof(suffix) + 2 || path[args - 1] != '\0' ||
        !word_eq(path + 2, sizeof(suffix) - 1, suffix))
        return GBR_STORAGE_UNKNOWN;
    if (lc(path[0]) == 'e' && lc(path[1]) == 'f') return GBR_STORAGE_INTERNAL;
    if (lc(path[0]) == 'm' && lc(path[1]) == 's') return GBR_STORAGE_SD;
    return GBR_STORAGE_UNKNOWN;
}

static int parse_u32(const char *s, size_t n, uint32_t *out)
{
    uint32_t v = 0, base = 10, d;
    size_t i = 0;
    if (n == 0) return 0;
    if (n > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; i = 2; }
    if (i == n) return 0;
    for (; i < n; ++i) {
        char ch = lc(s[i]);
        if (ch >= '0' && ch <= '9') d = (uint32_t)(ch - '0');
        else if (base == 16 && ch >= 'a' && ch <= 'f') d = (uint32_t)(ch - 'a' + 10);
        else return 0;
        if (v > (0xFFFFFFFFu - d) / base) return 0;
        v = v * base + d;
    }
    *out = v;
    return 1;
}

/* ---------------------------------------------------------------- config */
void gbr_config_defaults(gbr_config *c)
{
    c->enabled = 1;
    c->auto_mode = GBR_AUTO_OFF;
    c->buttons = GBR_DEFAULT_BUTTONS;
    c->hold_ms = 3000;
    c->off_delay_ms = 100;
    c->mute = 1;
    c->cooldown_ms = 20000;
    c->only_if_bt_enabled = 1;
    c->vsh = 1;
    c->game = 1;
    c->pops = 1;
    c->diag = 0;
    /* Only the new INI opts in. Do not silently enable speaker output for
     * an older installation that may have opted out through diagnostics. */
    c->speaker_fallback = 0;
    c->monitor_s = 120;
    c->settle_ms = 2000;
    c->confirm_ms = 3000;
    c->on_gate_s = 60;
    c->warn = 0;
}

static const struct { const char *name; uint32_t bit; } k_btn[] = {
    { "select", GBR_BTN_SELECT }, { "start", GBR_BTN_START }, { "up", GBR_BTN_UP },
    { "right", GBR_BTN_RIGHT }, { "down", GBR_BTN_DOWN }, { "left", GBR_BTN_LEFT },
    { "l", GBR_BTN_L }, { "ltrigger", GBR_BTN_L }, { "r", GBR_BTN_R }, { "rtrigger", GBR_BTN_R },
    { "triangle", GBR_BTN_TRIANGLE }, { "circle", GBR_BTN_CIRCLE }, { "cross", GBR_BTN_CROSS }, { "x", GBR_BTN_CROSS },
    { "square", GBR_BTN_SQUARE }, { "home", GBR_BTN_HOME }, { "volup", GBR_BTN_VOLUP },
    { "voldown", GBR_BTN_VOLDOWN }, { "screen", GBR_BTN_SCREEN }, { "note", GBR_BTN_NOTE },
};

uint32_t gbr_parse_buttons(const char *s, size_t n)
{
    uint32_t mask = 0, v;
    size_t i = 0, j, k;
    while (i < n) {
        while (i < n && (is_space(s[i]) || s[i] == '+' || s[i] == '|' || s[i] == ',')) ++i;
        if (i >= n) break;
        j = i;
        while (j < n && !is_space(s[j]) && s[j] != '+' && s[j] != '|' && s[j] != ',') ++j;
        if (parse_u32(s + i, j - i, &v)) {
            mask |= v;
        } else {
            int found = 0;
            for (k = 0; k < sizeof(k_btn) / sizeof(k_btn[0]); ++k)
                if (word_eq(s + i, j - i, k_btn[k].name)) { mask |= k_btn[k].bit; found = 1; break; }
            if (!found) return 0;
        }
        i = j;
    }
    if (mask == 0 || (mask & ~GBR_BTN_ALLOWED) != 0) return 0;   /* NOTE/HOME/SCREEN/VOL refused */
    return mask;
}

static void set_num(gbr_config *c, uint32_t *field, const char *v, size_t n, uint32_t lo, uint32_t hi)
{
    uint32_t x;
    if (!parse_u32(v, n, &x)) { c->warn |= GBR_W_BAD_VALUE; return; }
    if (x < lo) { x = lo; c->warn |= GBR_W_CLAMPED; }
    if (x > hi) { x = hi; c->warn |= GBR_W_CLAMPED; }
    *field = x;
}

static void set_key(gbr_config *c, const char *k, size_t kn, const char *v, size_t vn)
{
    if (word_eq(k, kn, "restart_enabled")) set_num(c, &c->enabled, v, vn, 0, 1);
    else if (word_eq(k, kn, "restart_auto_mode")) {
        c->auto_mode = GBR_AUTO_OFF;
        /* RC1 and RC2 called ON "transition". */
        if (word_eq(v, vn, "on") || word_eq(v, vn, "transition"))
            c->auto_mode = GBR_AUTO_TRANSITION;
        else if (!word_eq(v, vn, "off")) c->warn |= GBR_W_BAD_VALUE;
    }
    else if (word_eq(k, kn, "restart_buttons")) {
        uint32_t m = gbr_parse_buttons(v, vn);
        if (m) c->buttons = m;
        else { c->buttons = GBR_DEFAULT_BUTTONS; c->warn |= GBR_W_BUTTONS; }
    }
    else if (word_eq(k, kn, "restart_mute")) set_num(c, &c->mute, v, vn, 0, 1);
    else if (word_eq(k, kn, "restart_hold_ms")) set_num(c, &c->hold_ms, v, vn, 1000, 10000);
    else if (word_eq(k, kn, "restart_off_delay_ms")) set_num(c, &c->off_delay_ms, v, vn, 100, 60000);
    else if (word_eq(k, kn, "restart_cooldown_ms")) set_num(c, &c->cooldown_ms, v, vn, 5000, 600000);
    else if (word_eq(k, kn, "restart_only_if_bt_enabled")) {
        uint32_t x = 1;
        if (!parse_u32(v, vn, &x) || x != 1) c->warn |= GBR_W_ONLY_IF;   /* stays 1 */
        c->only_if_bt_enabled = 1;
    }
    else if (word_eq(k, kn, "restart_vsh")) set_num(c, &c->vsh, v, vn, 0, 1);
    else if (word_eq(k, kn, "restart_game")) set_num(c, &c->game, v, vn, 0, 1);
    else if (word_eq(k, kn, "restart_pops")) set_num(c, &c->pops, v, vn, 0, 1);
    else if (word_eq(k, kn, "speaker_fallback")) {
        uint32_t x;
        if (!parse_u32(v, vn, &x) || x > 1) {
            c->speaker_fallback = 0;
            c->warn |= GBR_W_BAD_VALUE;
        } else c->speaker_fallback = x;
    }
    else if (word_eq(k, kn, "restart_diagnostic")) set_num(c, &c->diag, v, vn, 0, 2);
    else if (word_eq(k, kn, "restart_max_per_boot")) return; /* retired RC1 option */
    else if (word_eq(k, kn, "restart_monitor_s")) set_num(c, &c->monitor_s, v, vn, 10, 600);
    else if (word_eq(k, kn, "restart_settle_ms")) set_num(c, &c->settle_ms, v, vn, 0, 10000);
    else if (word_eq(k, kn, "restart_confirm_ms")) set_num(c, &c->confirm_ms, v, vn, 500, 30000);
    else if (word_eq(k, kn, "restart_on_gate_s")) set_num(c, &c->on_gate_s, v, vn, 5, 600);
    else if (kn > 8 && word_eq(k, 8, "restart_")) c->warn |= GBR_W_UNKNOWN_KEY;
}

void gbr_config_parse(gbr_config *c, const char *buf, size_t len)
{
    size_t i = 0;
    while (i < len) {
        size_t ls = i, le, eq, ks, ke, vs, ve;
        while (i < len && buf[i] != '\n') ++i;
        le = i;
        if (i < len) ++i;                        /* skip '\n' */
        while (ls < le && is_space(buf[ls])) ++ls;
        if (ls == le || buf[ls] == '#' || buf[ls] == ';') continue;
        for (eq = ls; eq < le && buf[eq] != '='; ++eq) {}
        if (eq == le) { c->warn |= GBR_W_BAD_VALUE; continue; }
        ks = ls;
        ke = eq;
        while (ke > ks && is_space(buf[ke - 1])) --ke;
        vs = eq + 1;
        ve = vs;
        while (ve < le && buf[ve] != '#' && buf[ve] != ';') ++ve;   /* inline comment */
        while (vs < ve && is_space(buf[vs])) ++vs;
        while (ve > vs && is_space(buf[ve - 1])) --ve;
        set_key(c, buf + ks, ke - ks, buf + vs, ve - vs);
    }
}

int gbr_mode_allowed(const gbr_config *c, uint32_t mode)
{
    if (mode == GBR_MODE_VSH) return c->vsh != 0;
    if (mode == GBR_MODE_GAME) return c->game != 0;
    if (mode == GBR_MODE_POPS) return c->pops != 0;
    return 0;                                    /* updater and anything unknown: never */
}

/* ------------------------------------------------------- hold detection */
int gbr_is_transition(uint32_t mode, uint32_t apitype)
{
    if (mode == GBR_MODE_VSH) return apitype == 0x210u;
    if (mode == GBR_MODE_POPS)
        return apitype == 0x112u || apitype == 0x113u || apitype == 0x114u ||
               apitype == 0x115u || apitype == 0x144u || apitype == 0x155u;
    if (mode == GBR_MODE_GAME)
        return apitype == 0x120u || (apitype >= 0x123u && apitype <= 0x126u) ||
               apitype == 0x141u || apitype == 0x152u ||
               apitype == 0x116u || apitype == 0x118u;
    return 0;
}

void gbr_hold_init(gbr_hold *h)
{
    h->since = 0;
    h->held = 0;
    h->armed = 0;      /* a button held at boot must be released first */
    h->fired = 0;
    h->init = 1;
}

int gbr_hold_update(gbr_hold *h, uint32_t buttons, uint32_t mask, uint32_t hold_us, uint32_t now,
                    uint32_t *held_ms)
{
    uint32_t cons = buttons & GBR_BTN_CONSIDER;
    int exact = mask != 0 && cons == mask;
    if (!h->init) gbr_hold_init(h);
    if ((buttons & mask) == 0) h->armed = 1;     /* trigger buttons fully released */
    if (exact) {
        if (!h->held) {
            h->held = 1;
            h->since = now;
            h->fired = 0;
            return GBR_HOLD_NONE;
        }
        if (h->armed && !h->fired && now - h->since >= hold_us) {
            h->fired = 1;
            h->armed = 0;
            *held_ms = (now - h->since) / 1000u;
            return GBR_HOLD_FIRE;
        }
        return GBR_HOLD_NONE;
    }
    if (h->held) {
        uint32_t len = now - h->since;
        h->held = 0;
        if (!h->fired && h->armed && len >= GBR_HOLD_SHORT_MIN_US) {
            *held_ms = len / 1000u;
            return GBR_HOLD_SHORT;
        }
    }
    return GBR_HOLD_NONE;
}

/* ------------------------------------------------ impose verification */
static uint32_t decode_hi_lo(uint32_t (*read32)(void *, uint32_t), void *ctx, uint32_t hi_off, uint32_t lo_off)
{
    uint32_t hi = read32(ctx, hi_off) & 0xFFFFu, lo = read32(ctx, lo_off) & 0xFFFFu;
    return (hi << 16) + (uint32_t)(int32_t)(int16_t)lo;
}

int gbr_imp_decide(uint32_t devkit, uint32_t text_addr, uint32_t text_size, uint32_t mod_hi,
                   uint32_t fn_get, uint32_t fn_set,
                   uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, gbr_imp *out)
{
    uint32_t delta = text_addr - GBR_IMP_CAP_BASE, a1, a2, a3;
    out->state_ptr = 0;
    out->bad_off = 0;
    if (devkit != GBK_DEVKIT_660 && devkit != GBK_DEVKIT_661) return GBR_IMP_UNSUPPORTED;
    if (text_size < 0x26CCu) return GBR_IMP_TOO_SMALL;
    if (fn_set != text_addr + GBR_IMP_SETPARAM_OFF || fn_get != text_addr + GBR_IMP_GETPARAM_OFF)
        return GBR_IMP_EXPORT;
    if (!fp_check(FP_RADIO, text_size, delta, read32, ctx, &out->bad_off))
        return GBR_IMP_MISMATCH;
    a1 = decode_hi_lo(read32, ctx, 0x25A8u, 0x25ACu);   /* Off:      lui s0 / lw v1,LO(s0) */
    a2 = decode_hi_lo(read32, ctx, 0x1618u, 0x161Cu);   /* SetParam: lui t4 / lw v0,LO(t4) */
    a3 = decode_hi_lo(read32, ctx, 0x24D0u, 0x24E8u);   /* On:       lui s1 / lw a0,LO(s1) */
    if (a1 != a2 || a1 != a3) { out->bad_off = 0x1618u; return GBR_IMP_MISMATCH; }
    if ((a1 & 3u) || a1 < text_addr || a1 + 4u > mod_hi) return GBR_IMP_RANGE;
    out->state_ptr = a1;
    return GBR_IMP_OK;
}

/* ------------------------------------------------------------ observation */
int gbr_obs_present(const gbr_obs *o)
{
    return o->bt_param == 1 && o->a2dp_ok && o->a2dp != GBR_A2DP_NONE;
}

int gbr_obs_configured(const gbr_obs *o)
{
    return gbr_obs_present(o) && o->a2dp >= 0;
}

/* -------------------------------------------------------------- event log */
void gbr_log_init(gbr_log *l)
{
    l->head = l->count = l->dropped = l->disabled = 0;
}

void gbr_log_put(gbr_log *l, uint32_t t_ms, int code, uint32_t att, int32_t a, int32_t b, int32_t c)
{
    gbr_ent *e;
    if (l->disabled) return;
    if (l->count >= GBR_LOG_MAX) {               /* keep the oldest: they explain the rest */
        l->dropped++;
        return;
    }
    e = &l->e[(l->head + l->count) % GBR_LOG_MAX];
    e->t_ms = t_ms;
    e->code = (uint16_t)code;
    e->att = (uint16_t)(att & 0xFFFFu);
    e->a = a;
    e->b = b;
    e->c = c;
    l->count++;
}

int gbr_log_take(gbr_log *l, gbr_ent *out)
{
    if (l->count == 0) return 0;
    *out = l->e[l->head];
    l->head = (l->head + 1u) % GBR_LOG_MAX;
    l->count--;
    return 1;
}

/* fmt flags: bit0/1/2 = a/b/c in hex; 8 = a is a reason name; 16 = a is an
 * outcome name; 32 = a is a stage (state) name */
typedef struct { const char *name, *la, *lb, *lc; unsigned fmt; } gbr_logdef;
static const gbr_logdef k_log[GBR_L_COUNT] = {
    { "?", "a", "b", "c", 7 },
    { "BOOT", "build", "devkit", "mode", 7 },
    { "CONFIG", "buttons", "hold_ms", "off_delay_ms", 1 },
    { "CONFIG2", "cooldown_ms", "monitor_s", "flags", 4 },
    { "SETUP", "what", "result", "detail", 4 },
    { "HOLD-SHORT", "held_ms", "need_ms", 0, 0 },
    { "TRIGGER", "held_ms", "buttons", "mode", 6 },
    { "REFUSED", "reason", "detail", "attempts", 8 },
    { "PRE-IMPOSE", "bt_param", "bt_active", "route_busy", 0 },
    { "PRE-DEVICE", "a2dp", "stream_bits", "astate_handle", 7 },
    { "OFF-REQUEST", "bt_param", "bt_active", "a2dp", 4 },
    { "OFF-RETURN", "ret", "ms", "entered", 1 },
    { "OFF-CONFIRMED", "bt_param", "bt_active", "ms_after_return", 0 },
    { "OFF-FAILED", "ret", "bt_param", "bt_active", 1 },
    { "OFF-DELAY-DONE", "configured_ms", "measured_ms", 0, 0 },
    { "ON-WAIT", "reason", "waited_ms", 0, 8 },
    { "ON-REQUEST", "bt_param", "bt_active", "off_ms", 0 },
    { "ON-RETURN", "ret", "ms", "entered", 1 },
    { "ON-CONFIRMED", "bt_param", "bt_active", "ms_after_return", 0 },
    { "ON-FAILED", "ret", "bt_param", "bt_active", 1 },
    { "PENDING", "stage", "ms", "entered", 32 },
    { "DEVICE-UP", "ms_after_on", "a2dp", 0, 2 },
    { "DEVICE-DOWN", "ms_after_on", 0, 0, 0 },
    { "CONFIGURED", "ms_after_on", "a2dp", 0, 2 },
    { "STREAM-FLAG", "ms_after_on", "bits", "started", 2 },
    { "BT-CHANGED", "bt_param", "bt_active", "ms_after_on", 0 },
    { "SAMPLE", "a2dp", "bits", "astate_handle", 7 },
    { "RESULT", "outcome", "present_ms", "configured_ms", 16 },
    { "RESULT2", "started_ms", "total_ms", "pre_present", 0 },
    { "ABANDON", "stage", "reason", "ms", 32 },
    { "ODD", "what", "x", "y", 6 },
    { "LOG-ROTATED", "size", 0, 0, 0 },
    { "LOG-DROPPED", "count", 0, 0, 0 },
    { "STARTUP-FAILED", "thread_setup", 0, 0, 0 },
    { "AUTO-DECISION", "status", "apitype", "detail", 2 },
    { "RADIO-RESERVATION", "status", "automatic", 0, 0 },
    { "LINK-OBSERVATION", "old_handle", "current_handle", "absence_seen", 0 },
    { "MUTE", "event", "mute", "detail", 4 },
    { "STARTUP", "entry_ms", "hooks_ready_ms", "ini_result", 4 },
    { "AUTO-TIMING", "since_init_ms", "ready_for_ms", "usb_clear_ms", 0 },
    { "SPEAKER", "phase", "selected", "detail", 4 },
    { "DETACH", "handle", "state", "flag", 0 },
    { "SLOTS", "previous", "current", "mute", 0 },
};

static const char *const k_reason[GBR_R_COUNT] = {
    "OK", "DISABLED", "MODE", "BUSY", "STUCK", "LIMIT", "COOLDOWN", "QUIT", "SUSPEND", "USB",
    "IMPOSE", "BT_UNKNOWN", "BT_ALREADY_OFF", "BT_INCONSISTENT", "BT_PAGE_OPEN", "ROUTE_BUSY",
    "UNSETTLED", "OP_BUSY", "LOG_UNWRITABLE", "AUTO_RATE_LIMIT", "STATE_UNAVAILABLE", "MUTE_UNAVAILABLE"
};
static const char *const k_outcome[11] = {
    "?", "STREAM_STARTED", "CONFIGURED", "CONNECTED_ONLY", "NO_DEVICE", "BT_LOST", "OFF_FAILED",
    "OFF_UNCONFIRMED", "ON_FAILED", "ABANDONED_BT_LEFT_OFF", "EXTERNAL_ON"
};
static const char *const k_stage[8] = {
    "IDLE", "OFF_CALL", "OFF_CONFIRM", "OFF_DELAY", "ON_GATE", "ON_CALL", "ON_CONFIRM", "MONITOR"
};

const char *gbr_log_name(int code)
{
    return (code > 0 && code < GBR_L_COUNT) ? k_log[code].name : "?";
}

const char *gbr_reason_name(int r)
{
    return (r >= 0 && r < GBR_R_COUNT) ? k_reason[r] : "?";
}

size_t gbr_put_str(char *buf, size_t pos, size_t cap, const char *s)
{
    while (*s && pos + 1 < cap) buf[pos++] = *s++;
    buf[pos < cap ? pos : cap - 1] = '\0';
    return pos;
}

size_t gbr_put_udec(char *buf, size_t pos, size_t cap, uint32_t v, int width)
{
    char tmp[12];
    int n = 0;
    do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v && n < 11);
    while (n < width && n < 11) tmp[n++] = '0';
    while (n > 0 && pos + 1 < cap) buf[pos++] = tmp[--n];
    buf[pos < cap ? pos : cap - 1] = '\0';
    return pos;
}

size_t gbr_put_dec(char *buf, size_t pos, size_t cap, int32_t v)
{
    if (v < 0) {
        pos = gbr_put_str(buf, pos, cap, "-");
        return gbr_put_udec(buf, pos, cap, (uint32_t)0 - (uint32_t)v, 0);
    }
    return gbr_put_udec(buf, pos, cap, (uint32_t)v, 0);
}

size_t gbr_put_hex(char *buf, size_t pos, size_t cap, uint32_t v)
{
    static const char hx[] = "0123456789ABCDEF";
    int i;
    pos = gbr_put_str(buf, pos, cap, "0x");
    for (i = 7; i >= 0 && pos + 1 < cap; --i) buf[pos++] = hx[(v >> (4 * i)) & 0xFu];
    buf[pos < cap ? pos : cap - 1] = '\0';
    return pos;
}

static size_t put_field(char *buf, size_t pos, size_t cap, const char *label, int32_t v, int hex,
                        const char *name)
{
    if (!label) return pos;
    pos = gbr_put_str(buf, pos, cap, " ");
    pos = gbr_put_str(buf, pos, cap, label);
    pos = gbr_put_str(buf, pos, cap, "=");
    if (name) return gbr_put_str(buf, pos, cap, name);
    return hex ? gbr_put_hex(buf, pos, cap, (uint32_t)v) : gbr_put_dec(buf, pos, cap, v);
}

size_t gbr_log_format(const gbr_ent *e, char *buf, size_t cap)
{
    const gbr_logdef *d = (e->code > 0 && e->code < GBR_L_COUNT) ? &k_log[e->code] : &k_log[0];
    const char *an = 0;
    size_t pos = 0;
    if (cap == 0) return 0;
    buf[0] = '\0';
    pos = gbr_put_udec(buf, pos, cap, e->t_ms / 1000u, 6);
    pos = gbr_put_str(buf, pos, cap, ".");
    pos = gbr_put_udec(buf, pos, cap, e->t_ms % 1000u, 3);
    pos = gbr_put_str(buf, pos, cap, " #");
    pos = gbr_put_udec(buf, pos, cap, e->att, 0);
    pos = gbr_put_str(buf, pos, cap, " ");
    pos = gbr_put_str(buf, pos, cap, d->name);
    if ((d->fmt & 8u) && e->a >= 0 && e->a < GBR_R_COUNT) an = k_reason[e->a];
    if ((d->fmt & 16u) && e->a > 0 && e->a <= 10) an = k_outcome[e->a];
    if ((d->fmt & 32u) && e->a >= 0 && e->a < 8) an = k_stage[e->a];
    pos = put_field(buf, pos, cap, d->la, e->a, (int)(d->fmt & 1u), an);
    pos = put_field(buf, pos, cap, d->lb, e->b, (int)(d->fmt & 2u), 0);
    pos = put_field(buf, pos, cap, d->lc, e->c, (int)(d->fmt & 4u), 0);
    return gbr_put_str(buf, pos, cap, "\r\n");
}

/* ---------------------------------------------------- restart state machine */
#define MS(us) ((int32_t)((us) / 1000u))

static void lg(gbr_log *l, const gbr_fsm *f, uint32_t ms, int code, int32_t a, int32_t b, int32_t c)
{
    gbr_log_put(l, ms, code, f->in_attempt ? f->att : 0u, a, b, c);
}

void gbr_fsm_init(gbr_fsm *f)
{
    size_t i;
    unsigned char *p = (unsigned char *)f;
    for (i = 0; i < sizeof(*f); ++i) p[i] = 0;
    f->st = GBR_S_IDLE;
}

static int dev_class(const gbr_obs *o)
{
    if (!o->a2dp_ok) return 4;
    if (o->a2dp == GBR_A2DP_NONE) return 0;
    if (o->a2dp == GBR_A2DP_UNCONF) return 1;
    return o->a2dp >= 0 ? 2 : 3;
}

void gbr_fsm_observe(gbr_fsm *f, const gbr_obs *o, uint32_t now)
{
    int32_t cls = dev_class(o);
    if (!f->s_init || cls != f->s_a2dp || o->route_busy != f->s_busy || o->bt_param != f->s_bt ||
        o->bt_active != f->s_act) {
        f->s_init = 1;
        f->s_a2dp = cls;
        f->s_busy = o->route_busy;
        f->s_bt = o->bt_param;
        f->s_act = o->bt_active;
        f->t_change = now;
    }
}

int gbr_precheck(const gbr_fsm *f, const gbr_config *c, const gbr_obs *o, uint32_t now, int32_t *detail)
{
    *detail = 0;
    if (!c->enabled) return GBR_R_DISABLED;
    if (!o->mode_ok) return GBR_R_MODE;
    if (f->stuck) return GBR_R_STUCK;
    /* Passive observation after confirmed ON can yield to another shortcut.
     * Never cut short an active call, unconfirmed ON or unsettled route. */
    if (f->st == GBR_S_MONITOR && !f->on_unconfirmed && o->a2dp_ok) {
        if (now - f->t_on < c->cooldown_ms * 1000u) {
            *detail = MS(c->cooldown_ms * 1000u - (now - f->t_on));
            return GBR_R_COOLDOWN;
        }
    } else if (f->st != GBR_S_IDLE) { *detail = f->st; return GBR_R_BUSY; }
    if (f->ever_ended && now - f->t_end < c->cooldown_ms * 1000u) {
        *detail = MS(c->cooldown_ms * 1000u - (now - f->t_end));   /* remaining */
        return GBR_R_COOLDOWN;
    }
    if (o->quitting) return GBR_R_QUIT;
    if (o->suspended) return GBR_R_SUSPEND;
    if (o->usb_unsafe) return GBR_R_USB;
    if (!o->imp_ok) return GBR_R_IMPOSE;
    if (o->bt_param < 0 || o->bt_active < 0) return GBR_R_BT_UNKNOWN;
    if (o->bt_param == 0 && o->bt_active == 0) return GBR_R_BT_OFF;
    if (o->bt_param != o->bt_active) {
        *detail = (int32_t)((uint32_t)o->bt_param | ((uint32_t)o->bt_active << 8));
        return GBR_R_BT_INCONSISTENT;
    }
    if (o->btpage) return GBR_R_BTPAGE;
    if (o->route_busy != 0) return GBR_R_ROUTE_BUSY;
    if (o->op != GBR_OP_IDLE) return GBR_R_OP_BUSY;
    if (!f->s_init || now - f->t_change < c->settle_ms * 1000u) {
        *detail = f->s_init ? MS(now - f->t_change) : -1;
        return GBR_R_UNSETTLED;
    }
    return GBR_R_OK;
}

int gbr_on_gate(const gbr_config *c, const gbr_obs *o)
{
    (void)c;
    if (o->quitting) return GBR_R_QUIT;
    if (o->suspended) return GBR_R_SUSPEND;
    if (o->usb_unsafe) return GBR_R_USB;
    if (!o->imp_ok) return GBR_R_IMPOSE;
    if (o->bt_param < 0 || o->bt_active < 0) return GBR_R_BT_UNKNOWN;
    if (o->bt_active != 0) return GBR_R_BT_INCONSISTENT;
    if (o->btpage) return GBR_R_BTPAGE;
    if (o->op != GBR_OP_IDLE) return GBR_R_OP_BUSY;
    return GBR_R_OK;
}

#define UNSET 0xFFFFFFFFu
static int32_t ms_or_none(uint32_t v)
{
    return v == UNSET ? -1 : (int32_t)v;
}

static void end_attempt(gbr_fsm *f, gbr_log *l, uint32_t now, uint32_t now_ms, int outcome)
{
    lg(l, f, now_ms, GBR_L_RESULT, outcome, ms_or_none(f->ms_present), ms_or_none(f->ms_conf));
    lg(l, f, now_ms, GBR_L_RESULT2, ms_or_none(f->ms_started), MS(now - f->t_trig), f->pre_present);
    /* Count passive observation toward cooldown after a confirmed ON. */
    f->t_end = f->st == GBR_S_MONITOR && !f->on_unconfirmed ? f->t_on : now;
    f->st = GBR_S_IDLE;
    f->in_attempt = 0;
    f->ever_ended = 1;
    f->flush = 1;
}

int gbr_trigger(gbr_fsm *f, const gbr_config *c, const gbr_obs *o, uint32_t now, uint32_t now_ms,
                uint32_t held_ms, gbr_log *l)
{
    int32_t detail;
    int why;

    f->flush = 1;
    why = gbr_precheck(f, c, o, now, &detail);
    if (why == GBR_R_OK) {
        if (f->st == GBR_S_MONITOR)
            end_attempt(f, l, now, now_ms, f->started ? GBR_OUT_STARTED : f->configured ?
                        GBR_OUT_CONFIGURED : f->present ? GBR_OUT_CONNECTED : GBR_OUT_NO_DEVICE);
        f->att++;
        f->in_attempt = 1;
    }
    lg(l, f, now_ms, GBR_L_TRIGGER, (int32_t)held_ms, (int32_t)c->buttons, (int32_t)o->mode);
    lg(l, f, now_ms, GBR_L_PRE_IMP, o->bt_param, o->bt_active, o->route_busy);
    lg(l, f, now_ms, GBR_L_PRE_DEV, o->a2dp_ok ? o->a2dp : -1, o->st_ok ? (int32_t)o->st_bits : -1,
       (int32_t)(((uint32_t)o->astate << 16) | ((uint32_t)o->handle & 0xFFFFu)));
    if (why != GBR_R_OK) {
        lg(l, f, now_ms, GBR_L_REFUSED, why, detail, (int32_t)f->att);
        return GBR_ACT_NONE;
    }
    f->st = GBR_S_OFF_CALL;
    f->t_trig = f->t_call = now;
    f->pend = 0;
    f->on_unconfirmed = 0;
    f->gate_why = -1;
    f->present = f->configured = f->started = 0;
    f->ms_present = f->ms_conf = f->ms_started = 0xFFFFFFFFu;
    f->pre_present = gbr_obs_present(o) ? 1 : 0;     /* RESULT2 c: device present before the restart */
    f->m_a2dp = o->a2dp;
    f->m_bits = 0xFFFFFFFFu;
    lg(l, f, now_ms, GBR_L_OFF_REQ, o->bt_param, o->bt_active, o->a2dp_ok ? o->a2dp : -1);
    return GBR_ACT_OFF;
}

static void call_wait(gbr_fsm *f, const gbr_obs *o, uint32_t now, uint32_t now_ms, gbr_log *l, int stage)
{
    uint32_t el = now - f->t_call;
    if ((f->pend < 1 && el >= GBR_PEND1_US) || (f->pend < 2 && el >= GBR_PEND2_US) ||
        (f->pend < 3 && el >= GBR_PEND3_US)) {
        f->pend = el >= GBR_PEND3_US ? 3 : el >= GBR_PEND2_US ? 2 : 1;
        f->stuck = 1;                    /* until it returns: no new attempt, ever, while pending */
        lg(l, f, now_ms, GBR_L_PENDING, stage, MS(el), o->op_entered);
        f->flush = 1;
    }
}

int gbr_step(gbr_fsm *f, const gbr_config *c, const gbr_obs *o, uint32_t now, uint32_t now_ms, gbr_log *l)
{
    int why;
    uint32_t ms_on;
    switch (f->st) {
    case GBR_S_IDLE:
        return GBR_ACT_NONE;

    case GBR_S_OFF_CALL:
    case GBR_S_ON_CALL: {
        int off = f->st == GBR_S_OFF_CALL;
        if (o->op != GBR_OP_DONE) {
            call_wait(f, o, now, now_ms, l, f->st);
            return GBR_ACT_NONE;
        }
        f->stuck = 0;
        f->t_ret = now;
        lg(l, f, now_ms, off ? GBR_L_OFF_RET : GBR_L_ON_RET, o->op_ret, (int32_t)o->op_ms, o->op_entered);
        f->flush = 1;
        f->ret = o->op_ret;                          /* used by the confirm stage */
        if (!o->op_entered) {                        /* nothing was changed by us */
            if (off) {
                end_attempt(f, l, now, now_ms, GBR_OUT_OFF_FAILED);
            } else if (o->op_ret == GBR_NC_EXTERNAL) {
                lg(l, f, now_ms, GBR_L_ODD, 1, o->bt_param, o->bt_active);   /* on already */
                f->st = GBR_S_MONITOR;
                f->t_on = now;
                f->t_sample = now;
                f->m_bits = 0xFFFFFFFFu;
            } else {
                end_attempt(f, l, now, now_ms, GBR_OUT_ABANDONED);
            }
            return GBR_ACT_NONE;
        }
        f->st = off ? GBR_S_OFF_CONFIRM : GBR_S_ON_CONFIRM;
        /* fall through to the confirmation with the same fresh observation */
        return gbr_step(f, c, o, now, now_ms, l);
    }

    case GBR_S_OFF_CONFIRM: {
        int32_t ret = f->ret;
        if (ret < 0) {
            lg(l, f, now_ms, GBR_L_OFF_FAILED, ret, o->bt_param, o->bt_active);
            end_attempt(f, l, now, now_ms, GBR_OUT_OFF_FAILED);   /* On is never issued */
            return GBR_ACT_NONE;
        }
        if (o->bt_param == 0 && o->bt_active == 0) {
            lg(l, f, now_ms, GBR_L_OFF_OK, o->bt_param, o->bt_active, MS(now - f->t_ret));
            f->st = GBR_S_DELAY;
            f->t_off = now;
            f->flush = 1;
            return GBR_ACT_NONE;
        }
        if (o->quitting || now - f->t_ret >= c->confirm_ms * 1000u) {
            lg(l, f, now_ms, GBR_L_OFF_FAILED, ret, o->bt_param, o->bt_active);
            end_attempt(f, l, now, now_ms, GBR_OUT_OFF_UNCONFIRMED);
        }
        return GBR_ACT_NONE;
    }

    case GBR_S_DELAY:
        if (o->bt_active == 1 && o->bt_param == 0) {
            lg(l, f, now_ms, GBR_L_ODD, 4, o->bt_param, o->bt_active);   /* active without request */
        }
        if (o->quitting) {
            lg(l, f, now_ms, GBR_L_ABANDON, f->st, GBR_R_QUIT, MS(now - f->t_off));
            end_attempt(f, l, now, now_ms, GBR_OUT_ABANDONED);
            return GBR_ACT_NONE;
        }
        if (now - f->t_off < c->off_delay_ms * 1000u) return GBR_ACT_NONE;
        lg(l, f, now_ms, GBR_L_DELAY, (int32_t)c->off_delay_ms, MS(now - f->t_off), 0);
        f->st = GBR_S_ON_GATE;
        f->t_gate = now;
        f->gate_why = -1;
        /* fall through */
    case GBR_S_ON_GATE:
        if (o->bt_param == 1) {                      /* someone (XMB) switched it on meanwhile */
            lg(l, f, now_ms, GBR_L_BT_CHANGE, o->bt_param, o->bt_active, 0);
            lg(l, f, now_ms, GBR_L_ODD, 2, o->bt_param, o->bt_active);
            f->st = GBR_S_MONITOR;
            f->t_on = now;
            f->t_sample = now;
            f->flush = 1;
            return GBR_ACT_NONE;
        }
        why = gbr_on_gate(c, o);
        if (why == GBR_R_OK) {
            lg(l, f, now_ms, GBR_L_ON_REQ, o->bt_param, o->bt_active, MS(now - f->t_off));
            f->st = GBR_S_ON_CALL;
            f->t_call = now;
            f->pend = 0;
            f->flush = 1;
            return GBR_ACT_ON;
        }
        if (why != f->gate_why) {
            f->gate_why = why;
            lg(l, f, now_ms, GBR_L_ON_WAIT, why, MS(now - f->t_gate), 0);
            f->flush = 1;
        }
        if (why == GBR_R_QUIT || now - f->t_gate >= c->on_gate_s * 1000000u) {
            lg(l, f, now_ms, GBR_L_ABANDON, f->st, why, MS(now - f->t_gate));
            end_attempt(f, l, now, now_ms, GBR_OUT_ABANDONED);
        }
        return GBR_ACT_NONE;

    case GBR_S_ON_CONFIRM: {
        int32_t ret = f->ret;
        if (ret < 0) {
            lg(l, f, now_ms, GBR_L_ON_FAILED, ret, o->bt_param, o->bt_active);
            end_attempt(f, l, now, now_ms, GBR_OUT_ON_FAILED);
            return GBR_ACT_NONE;
        }
        if (o->bt_param == 1 && o->bt_active == 1) {
            lg(l, f, now_ms, GBR_L_ON_OK, o->bt_param, o->bt_active, MS(now - f->t_ret));
        } else if (now - f->t_ret >= c->confirm_ms * 1000u || o->quitting) {
            lg(l, f, now_ms, GBR_L_ODD, 3, o->bt_param, o->bt_active);   /* On ok, state not active */
            f->on_unconfirmed = 1;
        } else {
            return GBR_ACT_NONE;
        }
        f->st = GBR_S_MONITOR;
        f->t_on = now;
        f->t_sample = now;
        f->m_bits = 0xFFFFFFFFu;
        f->flush = 1;
        return GBR_ACT_NONE;
    }

    case GBR_S_MONITOR: {
        int present = gbr_obs_present(o), conf = gbr_obs_configured(o);
        ms_on = now - f->t_on;
        if (o->quitting) {
            lg(l, f, now_ms, GBR_L_ABANDON, f->st, GBR_R_QUIT, MS(ms_on));
            end_attempt(f, l, now, now_ms, f->started ? GBR_OUT_STARTED : f->configured ?
                        GBR_OUT_CONFIGURED : f->present ? GBR_OUT_CONNECTED : GBR_OUT_NO_DEVICE);
            return GBR_ACT_NONE;
        }
        if (!f->on_unconfirmed && (o->bt_param == 0 || o->bt_active == 0)) {
            lg(l, f, now_ms, GBR_L_BT_CHANGE, o->bt_param, o->bt_active, MS(ms_on));
            end_attempt(f, l, now, now_ms, GBR_OUT_BT_LOST);
            return GBR_ACT_NONE;
        }
        if (f->on_unconfirmed && o->bt_param == 1 && o->bt_active == 1) {
            f->on_unconfirmed = 0;                   /* became active late */
            f->t_on = now;
            lg(l, f, now_ms, GBR_L_ON_OK, o->bt_param, o->bt_active, MS(now - f->t_ret));
        }
        if (present && !f->present) {
            f->present = 1;
            if (f->ms_present == 0xFFFFFFFFu) f->ms_present = (uint32_t)MS(ms_on);
            lg(l, f, now_ms, GBR_L_DEV_UP, MS(ms_on), o->a2dp, 0);
            f->flush = 1;
        } else if (!present && f->present) {
            f->present = 0;
            f->configured = 0;
            f->started = 0;
            lg(l, f, now_ms, GBR_L_DEV_DOWN, MS(ms_on), 0, 0);
            f->flush = 1;
        }
        if (conf && !f->configured) {
            f->configured = 1;
            f->t_conf = now;
            if (f->ms_conf == 0xFFFFFFFFu) f->ms_conf = (uint32_t)MS(ms_on);
            lg(l, f, now_ms, GBR_L_CONFIGURED, MS(ms_on), o->a2dp, 0);
            f->flush = 1;
        } else if (!conf && f->configured && present) {
            f->configured = 0;
            lg(l, f, now_ms, GBR_L_ODD, 5, o->a2dp, MS(ms_on));     /* configured -> not configured */
        }
        if (o->st_ok && present) {
            uint32_t bits = o->st_bits & 7u;
            int started = (int)(bits & 1u);
            if (bits != f->m_bits) {
                f->m_bits = bits;
                lg(l, f, now_ms, GBR_L_STREAM, MS(ms_on), (int32_t)bits, started);
                f->flush = 1;
            }
            if (started && !f->started) {
                f->started = 1;
                f->t_started = now;
                if (f->ms_started == 0xFFFFFFFFu) f->ms_started = (uint32_t)MS(ms_on);
            } else if (!started) {
                f->started = 0;
            }
        }
        if (c->diag >= 2 && now - f->t_sample >= GBR_SAMPLE_US) {
            f->t_sample = now;
            lg(l, f, now_ms, GBR_L_SAMPLE, o->a2dp_ok ? o->a2dp : -1, o->st_ok ? (int32_t)o->st_bits : -1,
               (int32_t)(((uint32_t)o->astate << 16) | ((uint32_t)o->handle & 0xFFFFu)));
        }
        if (f->started && now - f->t_started >= GBR_STARTED_HOLD_US) {
            end_attempt(f, l, now, now_ms, GBR_OUT_STARTED);
        } else if (!o->st_ok && f->configured && now - f->t_conf >= GBR_CONF_HOLD_US) {
            end_attempt(f, l, now, now_ms, GBR_OUT_CONFIGURED);
        } else if (ms_on >= c->monitor_s * 1000000u) {
            end_attempt(f, l, now, now_ms, f->started ? GBR_OUT_STARTED : f->configured ?
                        GBR_OUT_CONFIGURED : f->present ? GBR_OUT_CONNECTED : GBR_OUT_NO_DEVICE);
        }
        return GBR_ACT_NONE;
    }
    default:
        return GBR_ACT_NONE;
    }
}

void gbr_fsm_abort_off(gbr_fsm *f, uint32_t now, uint32_t now_ms, gbr_log *l)
{
    if (f->st != GBR_S_OFF_CALL) return;
    lg(l, f, now_ms, GBR_L_REFUSED, GBR_R_LOG, 0, (int32_t)f->att);
    f->st = GBR_S_IDLE;
    f->in_attempt = 0;
    f->ever_ended = 1;
    f->t_end = now;
}

void gbr_fsm_quit(gbr_fsm *f, uint32_t now_ms, gbr_log *l)
{
    if (f->st == GBR_S_IDLE) return;
    lg(l, f, now_ms, GBR_L_ABANDON, f->st, GBR_R_QUIT, -1);
    f->flush = 1;
}

/* ------------------------------------------------------ rc1 mute ownership */
void gbr_mute_init(gbr_mute *m)
{
    m->owned = m->inherited = m->unmute_sent = m->ready_seen = m->next_set = 0;
    m->ready_since = m->t_unmute = m->retries = m->next_try = 0;
}

void gbr_mute_take(gbr_mute *m, int inherited)
{
    gbr_mute_init(m);
    m->owned = 1;
    m->inherited = inherited ? 1 : 0;
}

int gbr_mute_audio_ready(const gbr_obs *o)
{
    return o->imp_ok && o->bt_param == 1 && o->bt_active == 1 && o->route_busy == 0 &&
           gbr_obs_configured(o) && o->selected == 1 && o->st_ok && (o->st_bits & 1u) != 0;
}

int gbr_mute_step(gbr_mute *m, int32_t mute, int ready, int busy, uint32_t now)
{
    if (!m->owned) return GBR_MUTE_NONE;
    if (mute == 0) {                              /* off: by us, or the user took control */
        int ours = m->unmute_sent;
        gbr_mute_init(m);
        return ours ? GBR_MUTE_RELEASED : GBR_MUTE_RELEASED_USER;
    }
    if (m->unmute_sent) {
        if (now - m->t_unmute < GBR_MUTE_VERIFY_US || mute != 1) return GBR_MUTE_NONE;
        m->unmute_sent = 0;
        m->retries++;
        m->next_try = now + (m->retries < 3 ? GBR_MUTE_RETRY1_US : GBR_MUTE_RETRY2_US);
        m->next_set = 1;
        m->ready_seen = 0;
        return GBR_MUTE_RETRY;
    }
    if (mute != 1 || !ready || busy) {            /* unknown, not usable yet, or executor busy */
        m->ready_seen = 0;
        return GBR_MUTE_NONE;
    }
    if (!m->ready_seen) {
        m->ready_seen = 1;
        m->ready_since = now;
        return GBR_MUTE_NONE;
    }
    if (now - m->ready_since < GBR_MUTE_STABLE_US) return GBR_MUTE_NONE;
    if (m->next_set && (int32_t)(now - m->next_try) < 0) return GBR_MUTE_NONE;
    m->unmute_sent = 1;
    m->t_unmute = now;
    return GBR_MUTE_UNMUTE;
}

void gbr_mute_record_make(uint64_t rec[3], uint64_t tick)
{
    rec[0] = GBR_MUTE_MAGIC;
    rec[1] = tick;
    rec[2] = ~tick;
}

int gbr_mute_record_check(const uint64_t rec[3], uint64_t now_tick)
{
    if (rec[0] != GBR_MUTE_MAGIC || rec[2] != ~rec[1] || rec[1] == 0 || rec[1] > now_tick) return 0;
    return now_tick - rec[1] <= GBR_MUTE_MAX_AGE_US;
}

static uint64_t radio_hash(const uint64_t *words)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    size_t i;
    for (i = 0; i < GBR_RADIO_WORDS - 1; ++i) {
        hash ^= words[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

int gbr_radio_read(gbr_radio_history *h, const uint64_t *words, size_t count, uint64_t now)
{
    size_t i;
    uint64_t previous = 0;
    h->last = 0;
    for (i = 0; i < GBR_RADIO_AUTO_MAX; ++i) h->auto_at[i] = 0;
    if (!now) return 0;
    if (count == 0) return 1;     /* no file */
    if (!words[0] || words[0] > now) return 0;
    if (count == 2) {
        if (words[1] != ~words[0]) return 0;
    } else if (count == GBR_RADIO_WORDS && words[GBR_RADIO_WORDS - 1] == radio_hash(words)) {
        for (i = 0; i < GBR_RADIO_AUTO_MAX; ++i) {
            uint64_t t = words[i + 1];
            if ((previous && t < previous) || t > words[0]) return 0;
            h->auto_at[i] = t;
            previous = t;
        }
    } else {
        return 0;
    }
    h->last = words[0];
    return 1;
}

int gbr_radio_admit(gbr_radio_history *h, uint64_t now, uint32_t cooldown_ms, int automatic)
{
    size_t i, keep = 0;
    if (!now || h->last > now) return GBR_RES_UNAVAILABLE;
    if (h->last && now - h->last < (uint64_t)cooldown_ms * 1000u) return GBR_RES_COOLDOWN;
    for (i = 0; i < GBR_RADIO_AUTO_MAX; ++i)
        if (h->auto_at[i] && now - h->auto_at[i] < GBR_RADIO_WINDOW_US)
            h->auto_at[keep++] = h->auto_at[i];
    if (automatic && keep == GBR_RADIO_AUTO_MAX) return GBR_RES_LIMIT;
    if (automatic) h->auto_at[keep++] = now;
    /* Persist oldest-first with any unused entries leading. */
    for (i = GBR_RADIO_AUTO_MAX; i > 0; --i)
        h->auto_at[i - 1] = i > GBR_RADIO_AUTO_MAX - keep ?
                            h->auto_at[i - (GBR_RADIO_AUTO_MAX - keep) - 1] : 0;
    h->last = now;
    return GBR_RES_OK;
}

void gbr_radio_encode(const gbr_radio_history *h, uint64_t words[GBR_RADIO_WORDS])
{
    size_t i;
    words[0] = h->last;
    for (i = 0; i < GBR_RADIO_AUTO_MAX; ++i) words[i + 1] = h->auto_at[i];
    words[GBR_RADIO_WORDS - 1] = radio_hash(words);
}
