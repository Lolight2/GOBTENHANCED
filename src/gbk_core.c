/* GoBtKeeper portable core. See gbk_core.h. */
#include "gbk_core.h"
#include "fingerprint.h"

/* ---------------------------------------------------------------- platform */
int gbk_supported(uint32_t model, uint32_t devkit)
{
    /* The Sony layouts matter. SystemControl version numbering varies by CFW. */
    return model == GBK_MODEL_GO && (devkit == GBK_DEVKIT_660 || devkit == GBK_DEVKIT_661);
}

/* ------------------------------------------------------------------ config */
void gbk_config_defaults(gbk_config *c)
{
    c->enabled = 1;
    c->pairing = 1;
    c->audio_recovery = 1;
    c->connect_refresh = 1;
    c->connect_delay_ms = 1000;
    c->auto_recovery = 1;
    c->auto_delay_s = 8;
    c->manual_trigger = 0;
    c->buttons = GBK_BTN_LTRIGGER | GBK_BTN_RTRIGGER | GBK_BTN_START;
    c->hold_ms = 2000;
    c->max_per_boot = 30;
    c->cooldown_s = 20;
    c->mute_guard = 1;
    c->event_log = 0;
    c->audio_start_test = 0;
    c->auto_audio_start = 0;
    c->auto_start_delay_ms = 0;            /* 0.5.0: readiness-driven, no fixed wait */
    c->hid_query_timeout = 0;
    c->hid_query_timeout_ms = 5000;
    c->astart_diag = 0;                     /* HW24: opt-in, bounded, read-only */
    c->astart_force = 0;
}

static int parse_u32(const char *s, size_t n, uint32_t *out)
{
    uint32_t v = 0;
    size_t i = 0;
    int base = 10, digits = 0;
    if (n >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; i = 2; }
    for (; i < n; ++i) {
        char ch = s[i];
        uint32_t d;
        if (ch >= '0' && ch <= '9') d = (uint32_t)(ch - '0');
        else if (base == 16 && ch >= 'a' && ch <= 'f') d = (uint32_t)(ch - 'a' + 10);
        else if (base == 16 && ch >= 'A' && ch <= 'F') d = (uint32_t)(ch - 'A' + 10);
        else return 0;
        if (v > (0xFFFFFFFFu - d) / (uint32_t)base) return 0;   /* overflow */
        v = v * (uint32_t)base + d;
        digits++;
    }
    if (!digits) return 0;
    *out = v;
    return 1;
}

static int key_is(const char *k, size_t n, const char *name)
{
    size_t i;
    for (i = 0; i < n && name[i]; ++i)
        if (k[i] != name[i]) return 0;
    return i == n && name[i] == 0;
}

static void set_key(gbk_config *c, const char *k, size_t kn, uint32_t v)
{
    if (key_is(k, kn, "enabled") && v <= 1) c->enabled = v;
    else if (key_is(k, kn, "pairing") && v <= 1) c->pairing = v;
    else if (key_is(k, kn, "audio_recovery") && v <= 1) c->audio_recovery = v;
    else if (key_is(k, kn, "connect_refresh") && v <= 1) c->connect_refresh = v;
    else if (key_is(k, kn, "connect_refresh_delay_ms") && v <= GBK_DELAY_MAX_MS) c->connect_delay_ms = v;
    else if (key_is(k, kn, "auto_recovery") && v <= 1) c->auto_recovery = v;
    else if (key_is(k, kn, "auto_delay_s") && v >= 4 && v <= 120) c->auto_delay_s = v;
    else if (key_is(k, kn, "manual_trigger") && v <= 1) c->manual_trigger = v;
    else if (key_is(k, kn, "manual_buttons")) {
        /* Digital buttons only, at least two, and never SELECT (it opens the
         * PRO VSH menu on release) - hardware 2026-11-17. */
        uint32_t n = 0, b;
        for (b = v; b; b &= b - 1) n++;
        if ((v & ~GBK_BTN_RELEVANT) == 0 && !(v & GBK_BTN_SELECT) && n >= 2) c->buttons = v;
    }
    else if (key_is(k, kn, "manual_hold_ms") && v >= 500 && v <= 10000) c->hold_ms = v;
    else if (key_is(k, kn, "max_per_boot") && v >= 1 && v <= 100) c->max_per_boot = v;
    else if (key_is(k, kn, "cooldown_s") && v >= 10 && v <= 3600) c->cooldown_s = v;
    else if (key_is(k, kn, "mute_guard") && v <= 1) c->mute_guard = v;
    else if (key_is(k, kn, "event_log") && v <= 2) c->event_log = v;
    else if (key_is(k, kn, "audio_start_test") && v <= 1) c->audio_start_test = v;
    else if (key_is(k, kn, "auto_audio_start") && v <= 1) c->auto_audio_start = v;
    else if (key_is(k, kn, "auto_audio_start_delay_ms") && v <= GBK_AS_DELAY_MAX_MS)
        c->auto_start_delay_ms = v;
    else if (key_is(k, kn, "hid_query_timeout") && v <= 1) c->hid_query_timeout = v;
    else if (key_is(k, kn, "hid_query_timeout_ms") && v >= GBK_HQ_TIMEOUT_MIN_MS && v <= GBK_HQ_TIMEOUT_MAX_MS)
        c->hid_query_timeout_ms = v;
    else if (key_is(k, kn, "astart_diag") && v <= 1) c->astart_diag = v;       /* HW24 */
    else if (key_is(k, kn, "astart_force") && v <= 1) c->astart_force = v;     /* HW24 */
}

static int is_space(char ch) { return ch == ' ' || ch == '\t' || ch == '\r'; }

void gbk_config_parse(gbk_config *c, const char *buf, size_t len)
{
    size_t i = 0;
    while (i < len) {
        size_t ls = i, le, ks, ke, vs, ve, eq;
        while (i < len && buf[i] != '\n') i++;
        le = i;
        if (i < len) i++;
        while (ls < le && is_space(buf[ls])) ls++;
        if (ls >= le || buf[ls] == '#' || buf[ls] == ';' || buf[ls] == '[') continue;
        for (eq = ls; eq < le && buf[eq] != '='; ++eq) {}
        if (eq >= le) continue;
        ks = ls; ke = eq;
        while (ke > ks && is_space(buf[ke - 1])) ke--;
        vs = eq + 1;
        ve = le;
        while (vs < ve && is_space(buf[vs])) vs++;
        {   /* strip trailing comment */
            size_t j;
            for (j = vs; j < ve; ++j) if (buf[j] == '#' || buf[j] == ';') { ve = j; break; }
        }
        while (ve > vs && is_space(buf[ve - 1])) ve--;
        {
            uint32_t v;
            if (ke > ks && parse_u32(buf + vs, ve - vs, &v)) set_key(c, buf + ks, ke - ks, v);
        }
    }
}

size_t gbk_config_usable_len(const char *buf, size_t n, int buffer_full)
{
    size_t i;
    if (!buffer_full) return n;
    for (i = n; i > 0; --i)
        if (buf[i - 1] == '\n') return i;
    return 0;
}

/* --------------------------------------------------------- pairing compat */
/* Only the two supported pairing states may share a fingerprint. */
static uint32_t pair_read(void *ctx, uint32_t off)
{
    uint32_t i = (off - GBK_PAIR_WIN_OFF) / 4u;
    return i == GBK_PAIR_IDX1 || i == GBK_PAIR_IDX2 ? 0u : ((const uint32_t *)ctx)[i];
}

int gbk_pair_decide(uint32_t devkit, uint32_t text_size, const uint32_t *w)
{
    int orig, patched;
    if (devkit != GBK_DEVKIT_660 && devkit != GBK_DEVKIT_661) return GBK_PAIR_UNSUPPORTED;
    if (text_size < GBK_PAIR_WIN_OFF + 4u * GBK_PAIR_WIN_WORDS) return GBK_PAIR_TOO_SMALL;
    orig = w[GBK_PAIR_IDX1] == GBK_PAIR_ORIG1 && w[GBK_PAIR_IDX2] == GBK_PAIR_ORIG2;
    patched = w[GBK_PAIR_IDX1] == GBK_PAIR_NEW1 && w[GBK_PAIR_IDX2] == GBK_PAIR_NEW2;
    if ((!orig && !patched) || !fp_check(FP_PAIR, text_size, 0, pair_read, (void *)w, NULL))
        return GBK_PAIR_MISMATCH;
    return orig ? GBK_PAIR_APPLY : GBK_PAIR_ALREADY;
}

/* ------------------------------------------------------------ button chord */
void gbk_chord_init(gbk_chord *c)
{
    c->since = 0;
    c->armed = 0;
    c->held = 0;
    c->init = 1;
}

int gbk_chord_update(gbk_chord *c, uint32_t buttons, uint32_t mask, uint32_t hold_us, uint32_t now)
{
    uint32_t rel = buttons & GBK_BTN_RELEVANT;
    int active = mask != 0 && (rel & mask) == mask && (rel & ~mask) == 0;
    if (!c->init) gbk_chord_init(c);
    if ((rel & mask) == 0) c->armed = 1;          /* fully released: may fire again */
    if (!active) {
        c->held = 0;
        return 0;
    }
    if (!c->held) {
        c->held = 1;
        c->since = now;
        return 0;
    }
    if (c->armed && now - c->since >= hold_us) {
        c->armed = 0;
        return 1;
    }
    return 0;
}

/* ----------------------------------------------- impose route-busy flag */
#define M_ALL  0xFFFFFFFFu
#define M_JUMP 0xFC000000u      /* j / jal: absolute target relocates */
#define M_HI   0xFFFF0000u      /* lui / lw|sw with the state-pointer low half */

static const uint32_t sig_off_m[13] = {
    M_ALL, M_ALL, M_ALL, M_ALL, M_ALL, M_JUMP, M_ALL, M_ALL, M_ALL, M_HI, M_HI, M_ALL, M_ALL };
static const uint32_t sig_all6_m[6] = { M_ALL, M_ALL, M_ALL, M_ALL, M_ALL, M_ALL };
static const uint32_t sig_jmp_m[4] = { M_ALL, M_JUMP, M_ALL, M_ALL };
static const uint32_t sig_lo_m[4] = { M_ALL, M_HI, M_ALL, M_ALL };

const gbk_imp_sig gbk_imp_sigs[GBK_IMP_SIGS] = {
    { 0x2584u, 13u, sig_off_m },
    { 0x21ECu, 4u, sig_jmp_m },
    { 0x225Cu, 4u, sig_lo_m },
    { 0x23C0u, 4u, sig_jmp_m },
    { 0x2414u, 4u, sig_jmp_m },
    { 0x223Cu, 6u, sig_all6_m },
};

typedef struct {
    uint32_t (*read32)(void *, uint32_t);
    void *ctx;
    uint32_t hook;
    int ours;
} code_view;

static uint32_t route_read(void *ctx, uint32_t off)
{
    code_view *v = ctx;
    uint32_t i;
    for (i = 0; i < GBK_IMP_SIGS; ++i) {
        const gbk_imp_sig *s = &gbk_imp_sigs[i];
        if (off >= s->off && off < s->off + 4u*s->n)
            return v->read32(v->ctx, off) & s->mask[(off-s->off)/4u];
    }
    return 0;
}

uint32_t gbk_imp_verify(uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, uint32_t text_addr,
                        uint32_t text_size, uint32_t mod_lo, uint32_t mod_hi)
{
    uint32_t hi, lo, addr;
    code_view v = {read32, ctx, 0, 0};
    (void)text_addr;
    if (!fp_check(FP_ROUTE, text_size, 0, route_read, &v, NULL)) return 0;
    /* lui s0,HI ; lw v1,LO(s0)  ->  state pointer at HI<<16 + (int16)LO */
    hi = read32(ctx, 0x2584u + 4u * 9u) & 0xFFFFu;
    lo = read32(ctx, 0x2584u + 4u * 10u) & 0xFFFFu;
    if ((read32(ctx, 0x225Cu + 4u) & 0xFFFFu) != lo) return 0;     /* same pointer used */
    addr = (hi << 16) + (uint32_t)(int32_t)(int16_t)lo;
    if ((addr & 3u) || addr < mod_lo || addr + 4u > mod_hi) return 0;
    return addr;
}

/* ------------------------------ HID Device-ID query timeout (0.4.2-exp1) */


uint32_t gbk_jal_word(uint32_t target)
{
    return 0x0C000000u | ((target >> 2) & 0x03FFFFFFu);
}

static int hq_kaddr(uint32_t a)
{
    return !(a & 3u) && a >= 0x88000000u && a < 0x88400000u;
}

static uint32_t hid_read(void *ctx, uint32_t off)
{
    code_view *v = ctx;
    uint32_t live = v->read32(v->ctx, off);
    if (off == GBK_HQ_SITE_OFF && live == v->hook) {
        v->ours = 1;
        return gbk_jal_word(GBK_HQ_BASE_660 + GBK_HQ_QUERY_OFF);
    }
    return live;
}

static uint32_t table_read(void *ctx, uint32_t off)
{
    return ((const uint32_t *)ctx)[(off - GBK_HQ_OPS_TABLE_OFF) / 4u];
}

int gbk_hq_decide(uint32_t devkit, uint32_t text_addr, uint32_t text_size, uint32_t mod_hi,
                  uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, uint32_t tramp,
                  uint32_t op1_tramp, uint32_t op2_tramp, gbk_hq_plan *p)
{
    uint32_t delta = text_addr - GBK_HQ_BASE_660, i, site, hi, lo, q;
    const uint32_t tr[2] = { op1_tramp, op2_tramp };
    code_view view = {read32, ctx, 0, 0};
    uint32_t table[GBK_HQ_OPS_TABLE_N];
    p->site_word = p->queue = p->bad_off = 0;
    p->op_word[0] = p->op_word[1] = p->op_orig[0] = p->op_orig[1] = 0;
    p->site_ours = p->op_ours[0] = p->op_ours[1] = p->pad = 0;
    if (devkit != GBK_DEVKIT_660 && devkit != GBK_DEVKIT_661) return GBK_HQ_UNSUPPORTED;
    if (!fp_fits(FP_HID, text_size)) return GBK_HQ_TOO_SMALL;
    if (GBK_HQ_OPS_TABLE_OFF + 4u * GBK_HQ_OPS_TABLE_N > text_size) return GBK_HQ_TOO_SMALL;
    site = text_addr + GBK_HQ_SITE_OFF;
    if (!hq_kaddr(tramp) || (tramp & 0xF0000000u) != ((site + 4u) & 0xF0000000u) ||
        !hq_kaddr(op1_tramp) || !hq_kaddr(op2_tramp))
        return GBK_HQ_TRAMP_RANGE;
    p->site_word = gbk_jal_word(tramp);
    /* stage 1 and stage 2 code, relocation-aware */
    view.hook = p->site_word;
    if (!fp_check(FP_HID, text_size, delta, hid_read, &view, &p->bad_off))
        return GBK_HQ_MISMATCH;
    /* the call site must be jal <query> with the NULL-timeout delay slot */
    if (!view.ours && read32(ctx, GBK_HQ_SITE_OFF) != gbk_jal_word(text_addr + GBK_HQ_QUERY_OFF)) {
        p->bad_off = GBK_HQ_SITE_OFF;
        return GBK_HQ_MISMATCH;
    }
    if (read32(ctx, GBK_HQ_SITE_OFF + 4u) != GBK_HQ_DELAY_WORD) {
        p->bad_off = GBK_HQ_SITE_OFF + 4u;
        return GBK_HQ_MISMATCH;
    }
    /* op table: ids exact; fn words = relocated originals (R_MIPS_32), or ours for ops 1/2 */
    for (i = 0; i < GBK_HQ_OPS_TABLE_N; ++i) {
        uint32_t off = GBK_HQ_OPS_TABLE_OFF + 4u * i, live = read32(ctx, off);
        if (!(i & 1u)) {
            if (live != 1u + i/2u) { p->bad_off = off; return GBK_HQ_MISMATCH; }
            table[i] = live;
            continue;
        }
        if (i == 1u || i == 3u) {
            uint32_t k = i >> 1;
            /* The wrappers need the two original entry points even on a repeat install. */
            p->op_orig[k] = text_addr + (k ? 0x9CE4u : 0xAC10u);
            p->op_word[k] = tr[k];
            if (live == tr[k]) { p->op_ours[k] = 1; live = p->op_orig[k]; }
            if (live != p->op_orig[k]) { p->bad_off = off; return GBK_HQ_MISMATCH; }
        }
        table[i] = live - text_addr;
    }
    if (!fp_check(FP_TABLE, text_size, 0, table_read, table, &p->bad_off))
        return GBK_HQ_MISMATCH;
    /* lui v1,HI ; addiu a0,v1,LO -> the packet queue (read-only diagnostics) */
    hi = read32(ctx, GBK_HQ_QUEUE_LUI_OFF) & 0xFFFFu;
    lo = read32(ctx, GBK_HQ_QUEUE_LUI_OFF + 4u) & 0xFFFFu;
    q = (hi << 16) + (uint32_t)(int32_t)(int16_t)lo;
    if ((q & 3u) || q < text_addr + text_size || q + 20u > mod_hi) return GBK_HQ_QUEUE_RANGE;
    p->queue = q;
    p->site_ours = (uint8_t)view.ours;
    return view.ours && p->op_ours[0] && p->op_ours[1] ? GBK_HQ_ALREADY : GBK_HQ_APPLY;
}

/* -------------------------------------------------------------- USB safety */
int gbk_usb_unsafe(int usb_known, uint32_t usb_state)
{
    if (usb_known < 0) return 1;
    return usb_known == 1 && (usb_state & (GBK_USB_ACTIVATED | GBK_USB_CABLE)) != 0;
}

/* ------------------------------------------------------------ observations */
int gbk_obs_present(const gbk_obs *o)
{
    return o->bt_param == 1 && o->a2dp_ok && o->a2dp != GBK_A2DP_NONE;
}

int gbk_obs_configured(const gbk_obs *o)
{
    return gbk_obs_present(o) && o->a2dp >= 0;
}

int gbk_obs_unconfigured(const gbk_obs *o)
{
    return gbk_obs_present(o) && o->a2dp == GBK_A2DP_UNCONF;
}

/* ---------------------------------------------------------- session watch */
void gbk_sess_init(gbk_sess *s)
{
    s->have = s->present = s->configured = s->unconf = s->auto_done = s->loop = 0;
    s->busy_reported = s->pad = 0;
    s->since = s->unconf_since = s->last_duration = s->busy_since = 0;
    s->short_count = s->first_short = 0;
    s->conn_id = 0;
    s->hold_until = 0;
    s->hold = s->backoff = 0;
    s->pad2[0] = s->pad2[1] = 0;
    s->fail_count = s->fail_first = s->backoff_until = 0;
    s->last_resume = 0;
    s->gen = 0;
    s->pending = s->sel_seen = s->ready_n = s->refreshed = s->skip_reported = s->ok_noted = 0;
    s->pad3[0] = s->pad3[1] = 0;
    s->t_detect = s->t_conf = s->t_ready = s->t_start = s->t_end = 0;
    s->t_gone = s->absent_len = s->t_absent = s->busy_prev_len = s->busy_prev_end = 0;
    s->pre_busy = 0;
    s->pad4[0] = s->pad4[1] = s->pad4[2] = 0;
}

int gbk_sess_auto_result(gbk_sess *s, int ok, uint32_t now)
{
    if (ok) { s->fail_count = 0; return 0; }
    if (!s->fail_count || now - s->fail_first > GBK_LOOP_WINDOW_US) {
        s->fail_count = 1;
        s->fail_first = now;
        return 0;
    }
    if (++s->fail_count < 2) return 0;
    s->fail_count = 0;
    s->backoff = 1;
    s->backoff_until = now + GBK_BACKOFF_US;
    return 1;
}

void gbk_sess_backoff(gbk_sess *s, uint32_t now)
{
    s->fail_count = 0;
    s->backoff = 1;
    s->backoff_until = now + GBK_BACKOFF_US;
}

void gbk_sess_hold(gbk_sess *s, uint32_t until)
{
    s->hold = 1;
    s->hold_until = until;
}

int gbk_sess_update(gbk_sess *s, const gbk_obs *o, uint32_t now)
{
    int ev = 0, present, configured, unconf, held;
    /* No conclusions while suspended, or while the state cannot be read with
     * Bluetooth on (a failed read is not a disconnect). */
    if (o->suspended || (o->bt_param != 0 && (o->bt_param != 1 || !o->a2dp_ok))) return 0;
    held = s->hold && (int32_t)(s->hold_until - now) > 0;
    if (s->hold && !held) s->hold = 0;
    /* The radio is powered down during standby: a resume always ends the
     * session, so the reconnection after it is a genuine new connection. */
    if (o->resumed_at && o->resumed_at != s->last_resume) {
        s->last_resume = o->resumed_at;
        if (s->have) {
            s->present = 0;
            s->configured = 0;
            s->pending = 0;
            s->t_gone = 0;                   /* radio was off: a long absence */
            s->t_absent = 0;
            ev |= GBK_SE_RESUMED;
        }
    }
    present = gbk_obs_present(o);
    configured = gbk_obs_configured(o);
    unconf = gbk_obs_unconfigured(o) && o->selected == 1;
    if (!s->have) {
        /* Already connected when GoBtKeeper starts (e.g. VSH restart after a
         * game): not a new CONNECTION (gen stays 0, no refresh is scheduled),
         * but HW23 the audio start arms once for it: t_detect is set so the
         * boot arm has a valid detection time. */
        s->have = 1;
        s->present = (uint8_t)present;
        s->configured = (uint8_t)configured;
        s->since = now;
        if (present) {
            s->conn_id++;
            s->t_detect = now;
        }
    } else if (present && !s->present) {
        s->present = 1;
        s->configured = 0;
        s->since = now;
        s->conn_id++;
        ev |= GBK_SE_CONNECTED;
        s->absent_len = s->t_gone ? now - s->t_gone : 0xFFFFFFFFu;
        /* Sony's manual XMB Connect connects the device INSIDE a long impose
         * route operation (HW8: 4.4 s slot-connect, then impose's own stream
         * start); an automatic reconnect appears with impose idle. */
        s->pre_busy = (uint8_t)((s->busy_since && now - s->busy_since >= GBK_AS_LONG_OP_US) ||
                                (s->busy_prev_end && now - s->busy_prev_end <= GBK_AS_PRE_WINDOW_US &&
                                 s->busy_prev_len >= GBK_AS_LONG_OP_US));
        if (!held) {                         /* genuine: new generation */
            s->gen++;
            s->pending = 2;
            s->sel_seen = s->ready_n = s->refreshed = s->skip_reported = s->ok_noted = 0;
            s->t_detect = now;
            s->t_conf = s->t_ready = s->t_start = s->t_end = 0;
        }
    } else if (!present && s->present) {
        /* HW22: debounce. An absence shorter than GBK_ABS_MIN_US is treated
         * as observation flicker, not a real disconnect: nothing is
         * committed, the session continues, and any armed per-connection
         * recovery survives. Only a committed absence ends the session (and
         * records t_gone at the true start of the absence, so a later
         * reconnect measures the real absent_len) - however short it was. */
        if (!s->t_absent) s->t_absent = now ? now : 1;
        if (now - s->t_absent >= GBK_ABS_MIN_US) {
            uint32_t dur = s->t_absent - s->since;
            s->t_gone = s->t_absent;
            s->t_absent = 0;
            s->present = 0;
            s->configured = 0;
            s->last_duration = dur;
            ev |= GBK_SE_DISCONNECTED;
            if (!held && s->refreshed && s->t_end && (int32_t)(now - s->t_end) < (int32_t)GBK_FAIL_DROP_US) {
                ev |= GBK_SE_FAIL_DROP;      /* our refresh did not keep it up */
                if (gbk_sess_auto_result(s, 0, now)) ev |= GBK_SE_BACKOFF;
            }
            if (!held && o->bt_param == 1 && dur < GBK_SHORT_CONN_US) {   /* Bluetooth off is not a drop */
                if (!s->short_count || now - s->first_short > GBK_LOOP_WINDOW_US) {
                    s->short_count = 1;
                    s->first_short = now;
                } else {
                    s->short_count++;
                }
                if (s->short_count >= GBK_LOOP_COUNT && !s->loop) {
                    s->loop = 1;
                    ev |= GBK_SE_LOOP;
                }
            }
        }
    }
    if (present) s->t_absent = 0;               /* a flicker ended: nothing happened */
    if (present && configured && !s->configured) {
        s->configured = 1;
        ev |= GBK_SE_CONFIGURED;
    }
    /* A refresh counts as a success only once the connection outlived the
     * failure window after it (Moondrop: "configured", then dropped). */
    if (present && configured && s->refreshed && s->t_end && !s->ok_noted &&
        (int32_t)(now - s->t_end) >= (int32_t)GBK_FAIL_DROP_US) {
        s->ok_noted = 1;
        gbk_sess_auto_result(s, 1, now);
    }
    if (present && s->loop && now - s->since >= GBK_LOOP_CLEAR_US) {
        s->loop = 0;
        s->short_count = 0;
        ev |= GBK_SE_LOOP_CLEARED;
    }
    if (o->bt_param == 0 && s->loop) {          /* user restarted Bluetooth */
        s->loop = 0;
        s->short_count = 0;
        ev |= GBK_SE_LOOP_CLEARED;
    }
    if (unconf) {
        if (!s->unconf) { s->unconf = 1; s->unconf_since = now; }
    } else {
        s->unconf = 0;
    }
    if (o->route_busy == 1) {
        if (!s->busy_since) s->busy_since = now ? now : 1;
        if (!s->busy_reported && now - s->busy_since >= GBK_BUSY_LONG_US) {
            s->busy_reported = 1;
            ev |= GBK_SE_BUSY_LONG;
        }
    } else if (o->route_busy == 0) {
        if (s->busy_since) {
            s->busy_prev_len = now - s->busy_since;
            s->busy_prev_end = now ? now : 1;
        }
        s->busy_since = 0;
        s->busy_reported = 0;
    }
    return ev;
}

int gbk_sched_step(gbk_sess *s, const gbk_config *c, const gbk_obs *o, uint32_t now, int *arg)
{
    int conf_ok, unconf_ok, ready;
    uint32_t limit;
    *arg = 0;
    if (!s->pending) return GBK_SCH_NONE;
    if (s->pending == 2) {
        s->pending = 1;
        if (!c->enabled || !c->audio_recovery || (!c->connect_refresh && !c->auto_recovery)) {
            s->pending = 0;
            *arg = GBK_WHY_DISABLED;
            return GBK_SCH_SKIP;
        }
        if (s->backoff && (int32_t)(s->backoff_until - now) > 0) {
            s->pending = 0;
            *arg = GBK_WHY_BACKOFF;
            return GBK_SCH_SKIP;
        }
        *arg = (int)s->gen;
        return GBK_SCH_NEW;
    }
    /* cancellations: the connection is no longer one we may touch */
    if (o->suspended) { s->pending = 0; *arg = GBK_WHY_SUSPEND; return GBK_SCH_CANCEL; }
    if (o->bt_param == 0) { s->pending = 0; *arg = GBK_WHY_BT_OFF; return GBK_SCH_CANCEL; }
    /* HW22: cancel only on a COMMITTED disconnect - a sub-debounce flicker
     * must not cancel the pending refresh (readiness below restarts it). */
    if (!s->present) { s->pending = 0; *arg = GBK_WHY_DISCONNECT; return GBK_SCH_CANCEL; }
    if (gbk_usb_unsafe(o->usb_known, o->usb_state)) { s->pending = 0; *arg = GBK_WHY_USB; return GBK_SCH_CANCEL; }
    if (o->selected == 1) s->sel_seen = 1;
    else if (o->selected == 0 && s->sel_seen) { s->pending = 0; *arg = GBK_WHY_SPEAKER; return GBK_SCH_CANCEL; }
    if (gbk_obs_configured(o) && !s->t_conf) s->t_conf = now;
    /* bounded: whatever happens, a pending refresh ends at the timeout */
    limit = GBK_READY_TIMEOUT_US;
    if (c->connect_delay_ms * 1000u + 10000000u > limit) limit = c->connect_delay_ms * 1000u + 10000000u;
    if (c->auto_recovery && c->auto_delay_s * 1000000u + 5000000u > limit)
        limit = c->auto_delay_s * 1000000u + 5000000u;
    if (now - s->t_detect >= limit) {
        s->pending = 0;
        *arg = GBK_WHY_NOT_READY;
        return GBK_SCH_SKIP;
    }
    if (!c->connect_refresh && gbk_obs_configured(o)) { s->pending = 0; return GBK_SCH_NONE; }
    /* Sony readiness: route on Bluetooth (impose's own select done), no
     * impose route operation in flight, stream configured - stable. */
    conf_ok = c->connect_refresh && gbk_obs_configured(o);
    unconf_ok = c->auto_recovery && s->unconf && !s->loop &&
                now - s->unconf_since >= c->auto_delay_s * 1000000u;
    ready = o->selected == 1 && o->route_busy == 0 && o->fns_ok && (conf_ok || unconf_ok);
    if (ready) {
        if (!s->ready_n) s->t_ready = now;
        if (s->ready_n < 255) s->ready_n++;
    } else {
        s->ready_n = 0;
    }
    if (ready && s->ready_n >= GBK_READY_SAMPLES && now - s->t_ready >= GBK_READY_STABLE_US &&
        (!conf_ok || now - s->t_detect >= c->connect_delay_ms * 1000u)) {
        *arg = conf_ok ? GBK_TRIG_CONNECT : GBK_TRIG_AUTO;
        return GBK_SCH_DUE;
    }
    return GBK_SCH_NONE;
}

void gbk_sched_started(gbk_sess *s, uint32_t now)
{
    s->pending = 0;
    s->refreshed = 1;
    s->t_start = now;
}

void gbk_sched_refused(gbk_sess *s, int refusal)
{
    /* Sony or GoBtKeeper momentarily busy, cooldown, resume settling, the
     * Bluetooth page open: keep it pending (bounded by the timeout) and wait
     * for readiness to be stable again. Anything else ends it. */
    if (refusal == GBK_R_BUSY || refusal == GBK_R_ROUTE_BUSY || refusal == GBK_R_COOLDOWN ||
        refusal == GBK_R_SUSPEND || refusal == GBK_R_BTPAGE || refusal == GBK_R_MUTE_UNKNOWN) {
        s->ready_n = 0;
        return;
    }
    s->pending = 0;
}

void gbk_sched_finished(gbk_sess *s, uint32_t now)
{
    s->t_end = now ? now : 1;
}

int gbk_sess_fast(const gbk_sess *s)
{
    return s->pending != 0;
}

/* --------------------------------------------------------- reopen machine */
void gbk_rec_init(gbk_rec *r)
{
    r->st = GBK_S_IDLE;
    r->t0 = r->stable_since = r->last_end = 0;
    r->attempts = 0;
    r->issued = r->stable = r->have_end = r->mute_owned = r->wedged = r->trig = 0;
    r->unmute_sent = r->unmute_fails = 0;
    r->slot = 0;
    r->ev = GBK_E_NONE;
    r->ev_arg = 0;
}

int gbk_rec_active(const gbk_rec *r)
{
    return r->st != GBK_S_IDLE && r->st != GBK_S_STUCK;
}

static int resume_settled(const gbk_obs *o, uint32_t now)
{
    if (o->suspended) return 0;
    return o->resumed_at == 0 || now - o->resumed_at >= GBK_RESUME_SETTLE_US;
}

static int start_blocked(const gbk_obs *o, uint32_t now)
{
    return !resume_settled(o, now) || gbk_usb_unsafe(o->usb_known, o->usb_state) || o->btpage ||
           !o->fns_ok;
}

/* ------------------------------------------- audio-start experiment (0.3.1) */
int gbk_astart_check(const gbk_config *c, const gbk_obs *o, const gbk_astart_in *in, uint32_t now)
{
    if (!c->enabled || !c->audio_start_test) return GBK_AS_DISABLED;
    if (c->manual_trigger) return GBK_AS_CONFLICT;          /* one meaning per chord */
    if (in->inhibited) return GBK_AS_INHIBITED;             /* a call stayed pending */
    if (in->done) return GBK_AS_DONE;                       /* one call per connection */
    if (in->op != GBK_OP_IDLE) return GBK_AS_OP_BUSY;       /* includes a parked call */
    if (in->rec_active) return GBK_AS_RECOVERY;
    if (o->suspended || !resume_settled(o, now)) return GBK_AS_SUSPEND;
    if (gbk_usb_unsafe(o->usb_known, o->usb_state)) return GBK_AS_USB;
    if (o->bt_param != 1) return GBK_AS_BT_OFF;
    if (o->btpage) return GBK_AS_BTPAGE;
    if (!gbk_obs_present(o)) return GBK_AS_NO_DEVICE;
    if (!gbk_obs_configured(o)) return GBK_AS_UNCONFIGURED;
    if (o->selected != 1) return GBK_AS_NOT_SELECTED;
    if (o->route_busy != 0 || !o->fns_ok) return GBK_AS_ROUTE_BUSY;
    if (in->a2dp_state != 1) return GBK_AS_A2DP_STATE;
    if (in->handle <= 0) return GBK_AS_NO_HANDLE;
    if (!in->fn_ok) return GBK_AS_NO_FN;
    return GBK_AS_OK;
}

/* ------------------------------------------- automatic audio start (0.4.0) */
void gbk_as_init(gbk_as *a)
{
    a->gen = 0;
    a->called_gen = GBK_AS_NOGEN;
    a->t_ready = a->t_call = 0;
    a->calls = 0;
    a->pending = a->ready = a->sel_seen = a->inhibit = a->auto_off = a->watch = a->drops = 0;
    a->pad = 0;
    a->boot = 0;
    a->forced_gen = GBK_AS_NOGEN;           /* HW24 */
}

void gbk_as_called(gbk_as *a, uint32_t gen, uint32_t now)
{
    a->called_gen = gen;
    a->t_call = now;
    a->watch = 1;
    a->calls++;                             /* HW22: counts toward GBK_AS_MAX_CALLS */
}

int gbk_as_unexpected(int32_t ret)
{
    return ret != 0 && ret != (int32_t)0x802F0173u;
}

int gbk_as_fast(const gbk_as *a, const gbk_sess *s, uint32_t now)
{
    return a->pending && s->present && now - s->t_detect < GBK_AS_FAST_US;
}

int gbk_as_transient(int why)
{
    return why == GBK_AS_OP_BUSY || why == GBK_AS_UNCONFIGURED || why == GBK_AS_NOT_SELECTED ||
           why == GBK_AS_ROUTE_BUSY || why == GBK_AS_A2DP_STATE || why == GBK_AS_NO_HANDLE ||
           why == GBK_AS_BTPAGE;
}

void gbk_as_rearm(gbk_as *a, uint32_t gen)
{
    if (a->gen != gen || a->called_gen == gen || a->inhibit) return;   /* stale or already used */
    a->pending = 1;
    a->ready = 0;
}

/* ------------------------------------------- HW24 false-success / force (0.8.0) */
int gbk_as_force_ok(const gbk_config *c, const gbk_as *a, uint32_t gen, uint32_t pre_flag, int32_t result)
{
    /* A result-0 CAC2C439 call made with the session flag's bit0 already set
     * sent NO controller command (the gate's fast path): a false success.
     * One direct stream-start per generation may then be forced. */
    return c->astart_force && a->forced_gen != gen && a->calls < GBK_AS_MAX_CALLS &&
           (pre_flag & 1u) != 0u && result == 0;
}

void gbk_as_forced(gbk_as *a, uint32_t gen)
{
    a->forced_gen = gen;
    a->calls++;                             /* counts toward GBK_AS_MAX_CALLS */
}

int gbk_as_force_check(const gbk_config *c, const gbk_obs *o, const gbk_astart_in *in,
                       uint32_t now, uint32_t call_gen, uint32_t cur_gen)
{
    /* HW24-h: the forced start is the one extra call for ITS OWN generation, so
     * `done` is not checked - but the generation must still be current, and
     * every readable safety condition is re-checked at issue time. */
    if (!c->enabled || !c->astart_force) return GBK_AS_DISABLED;
    if (call_gen != cur_gen) return GBK_AS_STALE;
    if (in->inhibited) return GBK_AS_INHIBITED;
    if (in->op != GBK_OP_IDLE) return GBK_AS_OP_BUSY;
    if (in->rec_active) return GBK_AS_RECOVERY;
    if (o->suspended || !resume_settled(o, now)) return GBK_AS_SUSPEND;
    if (gbk_usb_unsafe(o->usb_known, o->usb_state)) return GBK_AS_USB;
    if (o->bt_param != 1) return GBK_AS_BT_OFF;
    if (o->btpage) return GBK_AS_BTPAGE;
    if (!gbk_obs_present(o)) return GBK_AS_NO_DEVICE;
    if (!gbk_obs_configured(o)) return GBK_AS_UNCONFIGURED;
    if (o->selected != 1) return GBK_AS_NOT_SELECTED;
    if (o->route_busy != 0 || !o->fns_ok) return GBK_AS_ROUTE_BUSY;
    if (in->a2dp_state != 1) return GBK_AS_A2DP_STATE;
    if (in->handle <= 0) return GBK_AS_NO_HANDLE;
    return GBK_AS_OK;
}

/* HW24: signature-checked sceBSMan pointers (see gbk_core.h). */
int gbk_asdiag_decide(uint32_t devkit, uint32_t text_addr, uint32_t text_size, uint32_t mod_hi,
                      uint32_t fn_gate, uint32_t fn_force,
                      uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, gbk_asdiag *out)
{
    uint32_t delta = text_addr - GBK_ASD_BASE_660, hi, lo, flag;
    if (devkit != GBK_DEVKIT_660 && devkit != GBK_DEVKIT_661) return GBK_ASD_UNSUPPORTED;
    if (text_size < GBK_ASD_GATEW_OFF + 4u * 11u) return GBK_ASD_TOO_SMALL;
    /* the exports must sit at their capture-relative offsets (uniform module
     * relocation); the jal words inside the windows are checked against the
     * same delta, which also proves each wrapper targets the verified body */
    if (fn_gate != text_addr + GBK_ASD_GATEW_OFF || fn_force != text_addr + GBK_ASD_FORCEW_OFF)
        return GBK_ASD_MISMATCH;
    if (!fp_check(FP_AUDIO, text_size, delta, read32, ctx, NULL)) return GBK_ASD_MISMATCH;
    /* decode the live session-flag address from the gate's lui/addiu */
    hi = read32(ctx, GBK_ASD_GATE_OFF + 8u) & 0xFFFFu;
    lo = read32(ctx, GBK_ASD_GATE_OFF + 12u) & 0xFFFFu;
    flag = (hi << 16) + (uint32_t)(int32_t)(int16_t)lo;
    if ((flag & 3u) || flag < text_addr || flag + 4u > mod_hi) return GBK_ASD_RANGE;
    out->flag = flag;
    out->force = fn_force;
    return GBK_ASD_OK;
}

int gbk_log_is_failure(int32_t code, int32_t a, int32_t b)
{
    switch (code) {
    case GBK_E_STUCK: case GBK_E_WEDGED: case GBK_E_UNMUTE_FAILED: case GBK_E_MUTE_LEFT_ON:
    case GBK_L_AS_PENDING: case GBK_L_AS_AUTO_OFF: case GBK_L_HQ_OVERDUE:
        return 1;
    case GBK_L_AS_RESULT:                       /* Sony error, or the call was not made */
        return gbk_as_unexpected(a) || b < 0;
    case GBK_L_HQ_SETUP: case GBK_L_PAIRING:    /* verification refused: feature off */
        return a < 0;
    case GBK_L_SETUP:                           /* threads/op wait errors; impose unverified */
        return a < 0 || (a == 1 && b == 0);
    default:
        return 0;
    }
}

static int as_end(gbk_as *a, int code, int why, int *arg)
{
    a->pending = 0;
    *arg = why;
    return code;
}

int gbk_as_step(gbk_as *a, const gbk_sess *s, const gbk_config *c, const gbk_obs *o, uint32_t now, int *arg)
{
    int ready;
    uint32_t stable_req, min_age;
    *arg = 0;
    if (a->watch) {                             /* did the link survive the last call? */
        if (!s->present || s->gen != a->called_gen) {
            a->watch = 0;
            /* HW22: a committed quick drop after a call only escalates the
             * stable window (below); it is NOT evidence that the call is
             * defective, so it never disables recovery (0.5.0: auto_off=2,
             * permanent). A sub-debounce flicker never gets here. */
            if (now - a->t_call < GBK_AS_DROP_US) {
                if (a->drops < 255u) a->drops++;
            } else {
                a->drops = 0;
            }
        } else if (now - a->t_call >= GBK_AS_DROP_US) {
            a->watch = 0;
            a->drops = 0;
        }
    }
    if (s->gen != a->gen) {                     /* a committed new connection */
        a->gen = s->gen;
        a->pending = a->ready = a->sel_seen = 0;
        if (!c->enabled || !c->auto_audio_start || !s->present) return GBK_ASCH_NONE;
        if (a->inhibit) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_INHIBITED, arg);
        if (a->auto_off) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_AUTO_OFF, arg);
        if (a->calls >= GBK_AS_MAX_CALLS) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_LIMIT, arg);
        if (s->pre_busy) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_MANUAL_INIT, arg);
        /* HW22: every committed reconnect is armed, whatever the absence
         * lasted (0.5.0 skipped absences < 2 s as flicker - Moondrop's real
         * drops live there). Flicker itself is filtered in gbk_sess_update. */
        a->pending = 1;
        *arg = (int)a->gen;
        return GBK_ASCH_NEW;
    }
    /* HW23: gen 0 = the device was already connected when this instance
     * started (VSH restart after a game, GAME/POPS load). No connect event is
     * ever seen, so the generation path above does not cover it. Arm ONE
     * guarded start for it, once per boot. */
    if (s->gen == 0 && a->gen == 0 && !a->boot && s->have && s->present) {
        a->boot = 1;
        if (!c->enabled || !c->auto_audio_start) return GBK_ASCH_NONE;
        if (a->inhibit) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_INHIBITED, arg);
        if (a->auto_off) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_AUTO_OFF, arg);
        if (a->calls >= GBK_AS_MAX_CALLS) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_LIMIT, arg);
        a->pending = 1;
        *arg = 0;
        return GBK_ASCH_NEW;
    }
    if (!a->pending) return GBK_ASCH_NONE;
    if (!c->enabled || !c->auto_audio_start) return as_end(a, GBK_ASCH_NONE, 0, arg);
    if (a->called_gen == a->gen) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_DONE, arg);   /* manual call */
    if (a->inhibit) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_INHIBITED, arg);
    if (a->auto_off) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_AUTO_OFF, arg);
    if (a->calls >= GBK_AS_MAX_CALLS) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_LIMIT, arg);
    if (o->suspended) return as_end(a, GBK_ASCH_CANCEL, GBK_ASW_SUSPEND, arg);
    if (o->bt_param == 0) return as_end(a, GBK_ASCH_CANCEL, GBK_ASW_BT_OFF, arg);
    /* HW22: cancel only on a COMMITTED disconnect; during a sub-debounce
     * flicker s->present is still set and readiness below restarts instead. */
    if (!s->present) return as_end(a, GBK_ASCH_CANCEL, GBK_ASW_DISCONNECT, arg);
    if (gbk_usb_unsafe(o->usb_known, o->usb_state)) return as_end(a, GBK_ASCH_CANCEL, GBK_ASW_USB, arg);
    if (o->selected == 1) a->sel_seen = 1;
    else if (o->selected == 0 && a->sel_seen) return as_end(a, GBK_ASCH_CANCEL, GBK_ASW_SPEAKER, arg);
    if (o->route_busy == 1 && s->busy_since && now - s->busy_since >= GBK_AS_LONG_OP_US)
        return as_end(a, GBK_ASCH_CANCEL, GBK_ASW_MANUAL_INIT, arg);    /* Sony route work */
    if (now - s->t_detect >= GBK_AS_PENDING_MAX_US) return as_end(a, GBK_ASCH_SKIP, GBK_ASW_TIMEOUT, arg);
    ready = gbk_obs_configured(o) && o->selected == 1 && o->route_busy == 0 && o->fns_ok && !o->btpage &&
            resume_settled(o, now);
    if (!ready) { a->ready = 0; return GBK_ASCH_NONE; }
    if (!a->ready) { a->ready = 1; a->t_ready = now; }
    /* HW22: after GBK_AS_DROP_COUNT quick post-call drops, demand a longer
     * uninterrupted readiness window: a flapping link gets no call, a stable
     * one still does (3 s after it became ready). */
    stable_req = a->drops >= GBK_AS_DROP_COUNT ? GBK_AS_STABLE_LONG_US : GBK_AS_STABLE_US;
    min_age = c->auto_start_delay_ms * 1000u;
    if (a->gen == 0) min_age += GBK_AS_BOOT_MIN_US;  /* HW23: let Sony's own bootstrap/start win first */
    if (now - s->t_detect >= min_age && now - a->t_ready >= stable_req) {
        a->pending = 0;
        return GBK_ASCH_DUE;
    }
    return GBK_ASCH_NONE;
}

static void go(gbk_rec *r, int st, uint32_t now)
{
    r->st = st;
    r->t0 = now;
    r->stable = 0;
    r->issued = 0;
}

static void emit(gbk_rec *r, int ev, int32_t arg)
{
    r->ev = ev;
    r->ev_arg = arg;
}

/* End of the attempt proper; the mute guard may continue in IDLE. */
static void end_attempt(gbk_rec *r, int ev, int32_t arg, uint32_t now)
{
    emit(r, ev, arg);
    r->last_end = now;
    r->have_end = 1;
    go(r, r->mute_owned ? GBK_S_UNMUTE_WAIT : GBK_S_IDLE, now);
}

int gbk_rec_trigger(gbk_rec *r, const gbk_config *c, const gbk_obs *o, uint32_t now, int op, int trig)
{
    int why = GBK_R_OK;
    r->ev = GBK_E_NONE;
    if (!c->enabled || !c->audio_recovery || (trig == GBK_TRIG_MANUAL && !c->manual_trigger) ||
        (trig == GBK_TRIG_AUTO && !c->auto_recovery) || (trig == GBK_TRIG_CONNECT && !c->connect_refresh))
        why = GBK_R_DISABLED;
    else if (r->st == GBK_S_STUCK) why = GBK_R_STUCK;
    else if (r->st != GBK_S_IDLE || op == GBK_OP_BUSY) why = GBK_R_BUSY;
    else if (!o->fns_ok) why = GBK_R_NO_FN;
    else if (r->attempts >= c->max_per_boot) why = GBK_R_LIMIT;
    else if (r->have_end && now - r->last_end < c->cooldown_s * 1000000u) why = GBK_R_COOLDOWN;
    else if (!resume_settled(o, now)) why = GBK_R_SUSPEND;
    else if (gbk_usb_unsafe(o->usb_known, o->usb_state)) why = GBK_R_USB;
    else if (o->bt_param != 1) why = GBK_R_BT_OFF;
    else if (!gbk_obs_present(o) || o->selected < 0) why = GBK_R_NO_DEVICE;
    else if (trig != GBK_TRIG_MANUAL && o->selected != 1) why = GBK_R_NO_DEVICE;
    else if (o->btpage) why = GBK_R_BTPAGE;
    else if (o->route_busy != 0) why = GBK_R_ROUTE_BUSY;
    else if (o->route_slot < 1 || o->route_slot > 8) why = GBK_R_NO_DEVICE;
    else if (c->mute_guard && o->selected == 1 && o->mute < 0) why = GBK_R_MUTE_UNKNOWN;
    if (why != GBK_R_OK) {
        emit(r, GBK_E_REFUSED, why);
        return why;
    }
    r->attempts++;
    r->trig = (uint8_t)trig;
    r->slot = o->route_slot;
    r->wedged = 0;
    emit(r, GBK_E_START, trig);
    if (o->selected != 1) go(r, GBK_S_SEL_CALL, now);           /* route already on speaker */
    else if (c->mute_guard && o->mute == 0) go(r, GBK_S_MUTE, now);
    else go(r, GBK_S_DESEL_CALL, now);
    return GBK_R_OK;
}

static int route_on_bt(const gbk_obs *o)
{
    return o->selected == 1 && gbk_obs_present(o);
}

/* A failed unmute keeps ownership: retried after 1 s (3 times), then every
 * 30 s while it is safe. The speaker is never forced on, and the mute
 * GoBtKeeper set is never forgotten while it is still on. */
static void unmute_failed(gbk_rec *r, int32_t code, uint32_t now)
{
    if (r->unmute_fails < 255) r->unmute_fails++;
    emit(r, r->unmute_fails == GBK_UNMUTE_TRIES ? GBK_E_MUTE_LEFT_ON : GBK_E_UNMUTE_FAILED, code);
    r->unmute_sent = 0;
    go(r, GBK_S_IDLE, now);
}

static uint32_t unmute_retry_us(const gbk_rec *r)
{
    return r->unmute_fails < GBK_UNMUTE_TRIES ? GBK_UNMUTE_DELAY_US : 30000000u;
}

/* Mute guard while idle: GoBtKeeper muted the speaker and the attempt ended
 * without the Bluetooth route back, or an unmute is unconfirmed/failed.
 * Ownership ends only when the mute is OBSERVED off. */
static int guard_idle(gbk_rec *r, const gbk_obs *o, uint32_t now)
{
    if (!r->mute_owned || r->st == GBK_S_STUCK) return GBK_A_NONE;
    if (o->mute == 0) {                         /* our unmute took effect, or the user unmuted */
        emit(r, GBK_E_MUTE_RELEASED, r->unmute_sent ? 3 : 1);
        r->mute_owned = 0;
        r->unmute_sent = 0;
        r->unmute_fails = 0;
        return GBK_A_NONE;
    }
    if (r->unmute_sent) {                       /* Sony said OK; mute still on */
        if (now - r->t0 >= GBK_UNMUTE_DELAY_US) unmute_failed(r, 0, now);
        return GBK_A_NONE;
    }
    if (o->bt_param == 0 || route_on_bt(o)) {   /* Bluetooth off by the user, or route back */
        if (!r->stable) { r->stable = 1; r->stable_since = now; }
        if (now - r->stable_since >= unmute_retry_us(r)) go(r, GBK_S_UNMUTE_CALL, now);
    } else {
        r->stable = 0;
    }
    return GBK_A_NONE;
}

int gbk_rec_step(gbk_rec *r, const gbk_config *c, const gbk_obs *o, uint32_t now, int op, int32_t op_result)
{
    uint32_t el = now - r->t0;
    (void)c;
    r->ev = GBK_E_NONE;
    switch (r->st) {
    case GBK_S_STUCK:
        return GBK_A_NONE;

    case GBK_S_IDLE:
        return guard_idle(r, o, now);

    case GBK_S_MUTE:
    case GBK_S_DESEL_CALL:
    case GBK_S_SEL_CALL:
    case GBK_S_UNMUTE_CALL: {
        int act = r->st == GBK_S_MUTE ? GBK_A_MUTE_ON : r->st == GBK_S_DESEL_CALL ? GBK_A_DESELECT
                : r->st == GBK_S_SEL_CALL ? GBK_A_SELECT : GBK_A_MUTE_OFF;
        uint32_t limit = r->st == GBK_S_SEL_CALL ? GBK_SEL_CALL_MAX_US : GBK_CALL_MAX_US;
        if (!r->issued) {
            if (op == GBK_OP_BUSY) return GBK_A_NONE;           /* never overlap */
            if (r->st == GBK_S_MUTE || r->st == GBK_S_DESEL_CALL) {
                if (start_blocked(o, now) || o->route_busy != 0 || o->bt_param != 1 || !route_on_bt(o)) {
                    end_attempt(r, GBK_E_ABORT_COND, r->st, now);   /* route untouched */
                    return GBK_A_NONE;
                }
            } else if (r->st == GBK_S_SEL_CALL) {
                if (start_blocked(o, now) || o->bt_param != 1 || o->route_busy != 0) {
                    end_attempt(r, GBK_E_ABORT_COND, r->st, now);
                    return GBK_A_NONE;
                }
            } else if (o->mute != 1) {                          /* UNMUTE: already unmuted */
                r->mute_owned = 0;
                emit(r, GBK_E_MUTE_RELEASED, 2);
                go(r, GBK_S_IDLE, now);
                return GBK_A_NONE;
            }
            r->issued = 1;
            r->t0 = now;
            return act;
        }
        if (op == GBK_OP_BUSY) {
            if (el >= limit) {
                /* A Sony call that does not return cannot be cancelled. The op
                 * thread stays parked in it; no further Bluetooth operation is
                 * issued in this boot. If the speaker was muted it stays muted
                 * (no unexpected speaker playback). */
                emit(r, GBK_E_STUCK, act);
                go(r, GBK_S_STUCK, now);
            }
            return GBK_A_NONE;
        }
        if (op != GBK_OP_DONE) return GBK_A_NONE;
        if (r->st == GBK_S_MUTE) {
            if (op_result < 0) { end_attempt(r, GBK_E_ABORT_CALL, op_result, now); return GBK_A_NONE; }
            r->mute_owned = 1;
            emit(r, GBK_E_MUTED, op_result);
            go(r, GBK_S_DESEL_CALL, now);
        } else if (r->st == GBK_S_DESEL_CALL) {
            if (op_result < 0) { end_attempt(r, GBK_E_ABORT_CALL, op_result, now); return GBK_A_NONE; }
            emit(r, GBK_E_DESELECTED, op_result);
            go(r, GBK_S_DESEL_WAIT, now);
        } else if (r->st == GBK_S_SEL_CALL) {
            if (op_result < 0 && op_result != (int32_t)0x802F011Du) {   /* 011D: already selected */
                end_attempt(r, GBK_E_ABORT_CALL, op_result, now);
                return GBK_A_NONE;
            }
            emit(r, GBK_E_SELECTED, op_result);
            go(r, GBK_S_SEL_WAIT, now);
        } else if (op_result < 0) {                             /* Sony refused the unmute */
            unmute_failed(r, op_result, now);
        } else {
            r->unmute_sent = 1;                                 /* confirmed by observation */
            emit(r, GBK_E_UNMUTED, op_result);
            go(r, GBK_S_IDLE, now);
        }
        return GBK_A_NONE;
    }

    case GBK_S_DESEL_WAIT:
        /* Route closed and impose idle again (no route operation in flight),
         * stable, before the route is opened again: never two impose route
         * operations at once. */
        if (gbk_usb_unsafe(o->usb_known, o->usb_state) || o->suspended) {
            end_attempt(r, GBK_E_ABORT_COND, r->st, now);
            return GBK_A_NONE;
        }
        if (el >= GBK_OBS_FRESH_US && o->selected == 0 && o->route_busy == 0) {
            if (!r->stable) { r->stable = 1; r->stable_since = now; }
            if (now - r->stable_since >= GBK_STABLE_US) { go(r, GBK_S_PAUSE, now); return GBK_A_NONE; }
        } else {
            r->stable = 0;
        }
        if (el >= GBK_DESEL_WAIT_MAX) {
            /* impose is stuck in a route operation inside sceBSMan: opening
             * the route now would run a second operation concurrently. */
            r->wedged = 1;
            end_attempt(r, GBK_E_WEDGED, o->route_busy, now);
        }
        return GBK_A_NONE;

    case GBK_S_PAUSE:
        if (el >= GBK_PAUSE_US) go(r, GBK_S_SEL_CALL, now);
        return GBK_A_NONE;

    case GBK_S_SEL_WAIT:
        if (el >= GBK_OBS_FRESH_US && route_on_bt(o) && gbk_obs_configured(o)) {
            end_attempt(r, GBK_E_DONE_CONFIGURED, o->a2dp, now);
            return GBK_A_NONE;
        }
        if (el >= GBK_SEL_WAIT_MAX) {
            if (!gbk_obs_present(o)) end_attempt(r, GBK_E_DONE_NO_DEVICE, o->a2dp, now);
            else end_attempt(r, GBK_E_DONE_UNCONFIGURED, o->a2dp, now);
        }
        return GBK_A_NONE;

    case GBK_S_UNMUTE_WAIT:
        /* Unmute only once audio goes to Bluetooth again (1 s stable). If it
         * does not within 3 s the speaker stays muted; the guard keeps
         * watching in IDLE. */
        if (o->mute == 0) {
            r->mute_owned = 0;
            r->unmute_fails = 0;
            emit(r, GBK_E_MUTE_RELEASED, 1);
            go(r, GBK_S_IDLE, now);
            return GBK_A_NONE;
        }
        if (route_on_bt(o) || o->bt_param == 0) {
            if (!r->stable) { r->stable = 1; r->stable_since = now; }
            if (now - r->stable_since >= GBK_UNMUTE_DELAY_US) go(r, GBK_S_UNMUTE_CALL, now);
            return GBK_A_NONE;
        }
        r->stable = 0;
        if (el >= 3u * GBK_UNMUTE_DELAY_US) {
            emit(r, GBK_E_MUTE_KEPT, o->selected);
            go(r, GBK_S_IDLE, now);
        }
        return GBK_A_NONE;
    }
    return GBK_A_NONE;
}

/* --------------------------------------------------------------- event log */
void gbk_log_init(gbk_log *l)
{
    l->head = l->count = l->dropped = 0;
}

void gbk_log_put(gbk_log *l, uint32_t time, int32_t code, int32_t a, int32_t b)
{
    gbk_logent *e;
    if (l->count == GBK_LOG_MAX) {             /* keep the oldest: they explain the rest */
        l->dropped++;
        return;
    }
    e = &l->e[(l->head + l->count) % GBK_LOG_MAX];
    e->time = time;
    e->code = code;
    e->a = a;
    e->b = b;
    l->count++;
}

int gbk_log_take(gbk_log *l, gbk_logent *out)
{
    if (!l->count) return 0;
    *out = l->e[l->head];
    l->head = (l->head + 1) % GBK_LOG_MAX;
    l->count--;
    return 1;
}

static const char *const g_names[] = {
    "none", "reopen-start", "speaker-muted", "route-closed", "route-opened", "speaker-unmuted",
    "done-stream-configured", "done-still-unconfigured", "done-no-device", "abort-conditions",
    "abort-call-failed", "WEDGED-impose-route-op", "STUCK-sony-call", "mute-released",
    "mute-kept-route-not-bluetooth", "unmute-failed-retrying", "unmute-failed-3x-retry-every-30s"
};

static const char *const g_lnames[] = {
    "boot", "pairing", "config", "chord", "setup", "connected", "disconnected",
    "stream-configured", "connection-loop", "connection-loop-cleared", "impose-route-op-long",
    "auto-reopen", "auto-backoff-30-min", "refresh-scheduled", "refresh-start", "refresh-timing",
    "refresh-skipped", "refresh-cancelled", "resume-session-ended", "drop-soon-after-refresh",
    "astart-request", "astart-skipped", "astart-call", "astart-result", "astart-PENDING-inhibited",
    "astart-after", "astart-cancelled", "astart-auto-off", "log-rotated",
    "hidq-setup", "hidq-call", "hidq-result", "hidq-OVERDUE", "hidq-queue", "hidq-op-call", "hidq-op-result",
    /* HW24 */
    "astart-pre", "astart-post", "astart-force-call", "astart-diag-setup"
};

const char *gbk_event_name(int32_t code)
{
    if (code >= 0 && (uint32_t)code < sizeof(g_names) / sizeof(g_names[0])) return g_names[code];
    if (code == GBK_E_REFUSED) return "refused";
    if (code >= 100 && (uint32_t)(code - 100) < sizeof(g_lnames) / sizeof(g_lnames[0]))
        return g_lnames[code - 100];
    return "event";
}

static size_t put_str(char *b, size_t n, size_t cap, const char *s)
{
    while (*s && n + 1 < cap) b[n++] = *s++;
    return n;
}

static size_t put_dec(char *b, size_t n, size_t cap, uint32_t v, int min_digits)
{
    char t[12];
    int k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 11);
    while (k < min_digits && k < 11) t[k++] = '0';
    while (k > 0 && n + 1 < cap) b[n++] = t[--k];
    return n;
}

static size_t put_hex(char *b, size_t n, size_t cap, uint32_t v)
{
    int s;
    n = put_str(b, n, cap, "0x");
    for (s = 28; s >= 0; s -= 4) {
        uint32_t d = (v >> s) & 15u;
        if (n + 1 < cap) b[n++] = (char)(d < 10 ? '0' + d : 'A' + d - 10);
    }
    return n;
}

size_t gbk_log_format(const gbk_logent *e, char *buf, size_t cap)
{
    size_t n = 0;
    if (!cap) return 0;
    n = put_str(buf, n, cap, "+");
    n = put_dec(buf, n, cap, e->time / 1000000u, 1);
    n = put_str(buf, n, cap, ".");
    n = put_dec(buf, n, cap, (e->time / 1000u) % 1000u, 3);
    n = put_str(buf, n, cap, "s ");
    n = put_str(buf, n, cap, gbk_event_name(e->code));
    n = put_str(buf, n, cap, " a=");
    n = put_hex(buf, n, cap, (uint32_t)e->a);
    n = put_str(buf, n, cap, " b=");
    n = put_hex(buf, n, cap, (uint32_t)e->b);
    n = put_str(buf, n, cap, "\n");
    buf[n] = 0;
    return n;
}
