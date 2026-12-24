/* GO Enhance Your Bluetooth! 0.1.0-rc7. Preserved Keeper pairing, SDP and stream start with one
 * lifecycle, one coordinator and one Sony-call executor for both features.
 * The radio operation uses Restart's verified impose paths and deadlines.
 */
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspthreadman_kernel.h>
#include <pspintrman_kernel.h>
#include <psploadcore.h>
#include <psputilsforkernel.h>
#include <pspsysmem_kernel.h>
#include <pspsysevent.h>
#include <pspctrl.h>
#include <string.h>

#include "gbk_core.h"
#include "gbr_core.h"
#include "pro_api.h"

PSP_MODULE_INFO("GOBTENHANCED", PSP_MODULE_KERNEL | PSP_MODULE_SINGLE_LOAD | PSP_MODULE_SINGLE_START, 0, 1);

#define GOBT_DIR "ef0:/seplugins/gobt"
static const char g_ini_path[] = GOBT_DIR "/gobt.ini";
static const char g_disable_path[] = GOBT_DIR "/DISABLE";
static const char g_audio_log_path[] = GOBT_DIR "/gobt-audio.log";
static const char g_audio_old_path[] = GOBT_DIR "/gobt-audio.old";
static const char g_restart_log_path[] = GOBT_DIR "/gobt.log";
static const char g_restart_old_path[] = GOBT_DIR "/gobt.old";
static int g_storage, g_ini_result;
#define LOG_ROTATE_BYTES (32u * 1024u)
#define LOG_MAX_BYTES (64u * 1024u)      /* hard cap if rotation fails: logging stops */

#define IMPOSE_MUTE        0x8
#define IMPOSE_BT_PARAM    0x800
#define IMPOSE_ROUTE_PARAM 0x1000

#define EV_OP   1u
#define EV_QUIT 2u

#define TICK_US          50000u   /* idle tick: presence probe (and chord) */
#define FAST_US          25000u   /* connection window: full observation */
#define OBS_IDLE_US      500000u
#define OBS_ACTIVE_US    200000u

/* --------------------------------------------------------- resolved fns */
typedef struct {
    const char *provider, *lib;
    u32 nid;
    u32 fn, uid, text;
} cached_fn;

static cached_fn g_fn_getparam = { "sceImpose_Driver", "sceImpose_driver", 0xDC3BECFFu, 0, 0, 0 };
static cached_fn g_fn_setparam = { "sceImpose_Driver", "sceImpose_driver", 0x3C318569u, 0, 0, 0 };
static cached_fn g_fn_deselect = { "sceImpose_Driver", "sceImpose_driver", 0xD3C10F9Bu, 0, 0, 0 };
static cached_fn g_fn_select   = { "sceImpose_Driver", "sceImpose_driver", 0xCBF27B10u, 0, 0, 0 };
static cached_fn g_fn_a2dp     = { "sceBSMan", "sceBSMan", 0xD4C83F6Bu, 0, 0, 0 };
static cached_fn g_fn_usbstate = { "sceUSB_Driver", "sceUsb", 0xC21645A4u, 0, 0, 0 };
static cached_fn g_fn_ctrl     = { "sceController_Service", "sceCtrl", 0x3A622550u, 0, 0, 0 };
/* A2DP stream start (no arguments) and its driver alias - the two
 * must resolve to the same address - plus two side-effect-free getters. */
static cached_fn g_fn_astart     = { "sceBSMan", "sceBSMan", 0xCAC2C439u, 0, 0, 0 };
static cached_fn g_fn_astart_drv = { "sceBSMan", "sceBSMan_driver", 0xBAC31FE5u, 0, 0, 0 };
static cached_fn g_fn_a2dpst     = { "sceBSMan", "sceBSMan", 0x66EF4B77u, 0, 0, 0 };
static cached_fn g_fn_ahandle    = { "sceBSMan", "sceBSMan", 0x2784A0DBu, 0, 0, 0 };
/* HW24: the gate wrapper (D3FBC761) and the direct stream-start wrapper
 * (3BBEBF8E) - both signature-verified in gbk_asdiag_decide before any use. */
static cached_fn g_fn_asd_gate   = { "sceBSMan", "sceBSMan", 0xD3FBC761u, 0, 0, 0 };
static cached_fn g_fn_asd_force  = { "sceBSMan", "sceBSMan", 0x3BBEBF8Eu, 0, 0, 0 };

/* ---------------------------------------------------------------- state */
static gbk_config g_cfg;
static gbk_rec g_rec;
static gbk_chord g_chord;
static gbk_sess g_sess;
static gbk_log g_log;
static gbk_obs g_obs;

static STMOD_HANDLER g_prev_handler;
static u32 r_mode;
static volatile u32 g_game_save_epoch;
/* g_evf: worker tick/quit; g_evf_op: op-thread requests. ONE waiter each - a
 * flag without PSP_EVENT_WAITMULTIPLE rejects a second waiter (EVF_MULTI);
 * 0.2.0-0.4.0-rc1 shared one flag; an op wait error exited the thread.
 * HW9's second request never reached the Sony-call marker. */
static SceUID g_evf = -1, g_evf_op = -1, g_worker = -1, g_opthr = -1;
static volatile int g_op_wait_err;                 /* last unexpected op-thread wait error */
#define WAIT_TIMEOUT_ERR ((int)0x800201A8)
static volatile int g_quit, g_worker_done;
static volatile int g_suspended;
static volatile u32 g_resumed_at;
static u32 g_devkit;

static volatile int g_op_state = GBK_OP_IDLE, g_op_act, g_op_arg;
static volatile s32 g_op_result;

/* audio-start experiment */
static gbk_as g_as;
static int g_as_pend, g_as_trig;
static u32 g_as_t0;
static volatile u32 g_as_called, g_as_returned;   /* set by the op thread */
/* HW24 false-success diagnostic / forced start */
static u32 g_asd_flag, g_asd_force;               /* verified sceBSMan addresses (0 = none) */
static int g_asd_valid, g_restart_flag_needed;
static u32 g_asd_uid, g_asd_text;                 /* module identity the verification binds to */
static u32 g_as_pre_flag;                         /* session flag word read before the call */
static volatile int g_as_force_pending;
static volatile u32 g_as_force_gen;               /* generation the pending force belongs to */
static int g_log_off;                             /* log could not be bounded: off for the boot */

/* verified impose state pointer location (0 = unverified/unavailable) */
static u32 g_imp_ptr, g_imp_uid, g_imp_text;
static int g_imp_checked;

static int g_usb_clear;
static u32 g_usb_clear_since;
static u32 g_log_quiet_since;
static char g_line[96];
static char g_ini_buf[4096];

static int sysevent_handler(int ev_id, char *ev_name, void *param, int *result);
static PspSysEventHandler g_sysevent = {
    sizeof(PspSysEventHandler), "GOBTENHANCEDSysEv", 0x00FFFF00, sysevent_handler, 0, 0, NULL, { 0 }
};

static u32 now_us(void) { return sceKernelGetSystemTimeLow(); }

/* event_log=2 (0.5.0 stable): only failures reach the file; the boot and
 * config lines are held in RAM and written once, ahead of the first failure
 * of the boot, so a normal boot never writes the log at all. */
static gbk_logent g_ctx[2];
static int g_ctx_n, g_ctx_written;

static void logev(s32 code, s32 a, s32 b)
{
    if (!g_cfg.event_log) return;
    int intr = sceKernelCpuSuspendIntr(), i;
    u32 t = now_us();
    /* HW24: with astart_diag=1 the bounded, event-triggered diag lines are
     * written even in failure-only mode (they only appear around calls). */
    int diag = g_cfg.astart_diag && (code == GBK_L_AS_PRE || code == GBK_L_AS_POST ||
                                     code == GBK_L_AS_FORCE || code == GBK_L_ASD_SETUP);
    if (g_cfg.event_log != 2 || diag) {
        gbk_log_put(&g_log, t, code, a, b);
    } else if (code == GBK_L_BOOT || code == GBK_L_CONFIG) {
        if (g_ctx_n < 2) {
            g_ctx[g_ctx_n].time = t;
            g_ctx[g_ctx_n].code = code;
            g_ctx[g_ctx_n].a = a;
            g_ctx[g_ctx_n].b = b;
            g_ctx_n++;
        }
    } else if (gbk_log_is_failure(code, a, b)) {
        if (!g_ctx_written) {
            for (i = 0; i < g_ctx_n; ++i) gbk_log_put(&g_log, g_ctx[i].time, g_ctx[i].code, g_ctx[i].a, g_ctx[i].b);
            g_ctx_written = 1;
        }
        gbk_log_put(&g_log, t, code, a, b);
    }
    sceKernelCpuResumeIntr(intr);
}

static SceModule2 *find_mod(const char *name)
{
    return (SceModule2 *)sceKernelFindModuleByName(name);
}

/* Returns a currently valid address or 0 (re-validated against the live
 * provider module before every use; re-resolved after a reload). */
static u32 cached_get(cached_fn *c)
{
    SceModule2 *m = find_mod(c->provider);
    u32 fn;
    if (!m) { c->fn = 0; return 0; }
    if (c->fn && (u32)m->modid == c->uid && m->text_addr == c->text && c->fn - m->text_addr < m->text_size)
        return c->fn;
    fn = sctrlHENFindFunction((char *)c->provider, (char *)c->lib, c->nid);
    if (!fn || fn - m->text_addr >= m->text_size || (fn & 3u)) fn = 0;
    c->fn = fn;
    c->uid = (u32)m->modid;
    c->text = m->text_addr;
    return fn;
}

static int call0(cached_fn *c, int *ok)
{
    int (*f)(void) = (int (*)(void))cached_get(c);
    *ok = f != NULL;
    return f ? f() : -1;
}

static int getparam(int id, int *ok)
{
    int (*f)(int) = (int (*)(int))cached_get(&g_fn_getparam);
    *ok = f != NULL;
    return f ? f(id) : -1;
}

/* ------------------------------------------------------ pairing compat */
static void pair_apply(SceModule2 *mod)
{
    u32 win[GBK_PAIR_WIN_WORDS];
    u32 base, i;
    int d, intr;
    if (!g_cfg.pairing || strcmp(mod->modname, "bluetooth_plugin_module") != 0) return;
    base = mod->text_addr + GBK_PAIR_WIN_OFF;
    if (mod->text_size < GBK_PAIR_WIN_OFF + 4u * GBK_PAIR_WIN_WORDS) {
        d = GBK_PAIR_TOO_SMALL;
    } else {
        intr = sceKernelCpuSuspendIntr();
        for (i = 0; i < GBK_PAIR_WIN_WORDS; ++i) win[i] = _lw(base + 4u * i);
        d = gbk_pair_decide(g_devkit, mod->text_size, win);
        if (d == GBK_PAIR_APPLY) {
            _sw(GBK_PAIR_NEW1, base + 4u * GBK_PAIR_IDX1);
            _sw(GBK_PAIR_NEW2, base + 4u * GBK_PAIR_IDX2);
            sceKernelDcacheWritebackInvalidateRange((void *)(base + 4u * GBK_PAIR_IDX1), 4);
            sceKernelDcacheWritebackInvalidateRange((void *)(base + 4u * GBK_PAIR_IDX2), 4);
            sceKernelIcacheInvalidateRange((void *)(base + 4u * GBK_PAIR_IDX1), 4);
            sceKernelIcacheInvalidateRange((void *)(base + 4u * GBK_PAIR_IDX2), 4);
        }
        sceKernelCpuResumeIntr(intr);
    }
    logev(GBK_L_PAIRING, d, (s32)mod->text_size);
}

/* ------------------------- HID query timeout (0.4.2-exp1 stage 1, 0.4.3-exp2 stage 2)
 * Stage 1 (HW19): one jal in sceBSMan's message-16 HID handler (+0xA1E4,
 * `jal query ; move a3,zero`) goes to gbk_hq_tramp (SceBSMan_W, 2 KiB stack).
 * Stage 2 (HW20): sceHIDSvc's registration then asks sceBSMan again through
 * the HID op table with NULL timeouts (op 1 Device ID, op 2 HID SDP record),
 * on the SceHIDSvc thread (3 KiB stack) under the same reboot mutex. Table
 * entries 1 and 2 point to gbk_hq_op1/gbk_hq_op2, which supply a fresh
 * budget only when the caller passed NULL; sceHIDSvc's own failure handling
 * does the rest (op 1: 0/0 and continue; op 2: registration fails, HID-only
 * close, which does not hold the reboot mutex).
 * All three words are verified together (gbk_hq_decide) and written together
 * or not at all. Wrappers: small frames, no I/O, no locks; they only call the
 * original Sony function and sceKernelGetSystemTimeLow and publish counters
 * the worker logs. The patches stay for the module's lifetime (also through
 * reboot-before); GoBtKeeper never unloads. The op wrappers are entered with
 * $gp = sceBSMan's (sceHIDSvc sets it); this module is built -G0. */
typedef int (*hq_query_fn)(int handle, unsigned short *vid, unsigned short *pid, unsigned int *timeout_us);
typedef int (*hq_op_fn)(int handle, void *arg, unsigned int *timeout_us);
static volatile u32 g_hq_fn;           /* live original query; set before the jal is written */
static volatile u32 g_hq_timeout_us;
static volatile u32 g_hq_calls, g_hq_done, g_hq_t0, g_hq_ms, g_hq_handle;
static volatile s32 g_hq_ret;
static u32 g_hq_uid, g_hq_text, g_hq_queue;
static int g_hq_installed;

/* stage 2: [0] = op 1, [1] = op 2 */
static volatile u32 g_op_fn[2];        /* live originals; set before the table words are written */
static volatile u32 g_op_calls[2], g_op_done[2], g_op_t0[2], g_op_ms[2], g_op_handle[2], g_op_null[2];
static volatile s32 g_op_ret[2];

int gbk_hq_tramp(int handle, unsigned short *vid, unsigned short *pid, unsigned int *unused)
    __attribute__((noinline, used));
int gbk_hq_tramp(int handle, unsigned short *vid, unsigned short *pid, unsigned int *unused)
{
    unsigned int cell = g_hq_timeout_us;     /* fresh per call: Sony consumes it */
    u32 t0 = sceKernelGetSystemTimeLow();
    int r;
    (void)unused;                             /* the verified site passes NULL */
    *vid = 0;                                 /* defined even if Sony never writes them */
    *pid = 0;
    g_hq_handle = (u32)handle;
    g_hq_t0 = t0 | 1u;
    g_hq_calls++;
    r = ((hq_query_fn)g_hq_fn)(handle, vid, pid, &cell);
    if (r < 0) {                              /* partial results (VID only) are not used */
        *vid = 0;
        *pid = 0;
    }
    g_hq_ms = (sceKernelGetSystemTimeLow() - t0) / 1000u;
    g_hq_ret = r;
    g_hq_t0 = 0;
    g_hq_done++;
    return r;
}

/* A caller-supplied timeout pointer is passed through untouched; NULL (what
 * sceHIDSvc 6.60 always passes) gets a fresh cell. Outputs are Sony's. */
static inline __attribute__((always_inline)) int hq_op(int k, int handle, void *arg, unsigned int *tmo)
{
    unsigned int cell = g_hq_timeout_us;
    u32 t0 = sceKernelGetSystemTimeLow();
    int r;
    g_op_handle[k] = (u32)handle;
    g_op_null[k] = tmo == NULL;
    g_op_t0[k] = t0 | 1u;
    g_op_calls[k]++;
    r = ((hq_op_fn)g_op_fn[k])(handle, arg, tmo ? tmo : &cell);
    g_op_ms[k] = (sceKernelGetSystemTimeLow() - t0) / 1000u;
    g_op_ret[k] = r;
    g_op_t0[k] = 0;
    g_op_done[k]++;
    return r;
}

int gbk_hq_op1(int handle, void *arg, unsigned int *tmo) __attribute__((noinline, used));
int gbk_hq_op1(int handle, void *arg, unsigned int *tmo)
{
    return hq_op(0, handle, arg, tmo);
}

int gbk_hq_op2(int handle, void *arg, unsigned int *tmo) __attribute__((noinline, used));
int gbk_hq_op2(int handle, void *arg, unsigned int *tmo)
{
    return hq_op(1, handle, arg, tmo);
}

static uint32_t bsm_read(void *ctx, uint32_t off)
{
    return _lw(*(u32 *)ctx + off);
}

static void hq_install(SceModule2 *m)
{
    u32 text, hi, site, t1, t2;
    gbk_hq_plan p;
    int d, intr;
    if (!g_cfg.hid_query_timeout || g_quit || !m || strcmp(m->modname, "sceBSMan") != 0) return;
    if (g_hq_installed && (u32)m->modid == g_hq_uid && m->text_addr == g_hq_text) return;
    text = m->text_addr;
    hi = text + m->text_size + m->data_size + m->bss_size;
    d = gbk_hq_decide(g_devkit, text, m->text_size, hi, bsm_read, &text, (u32)gbk_hq_tramp,
                      (u32)gbk_hq_op1, (u32)gbk_hq_op2, &p);
    if (d == GBK_HQ_APPLY || d == GBK_HQ_ALREADY) {
        site = text + GBK_HQ_SITE_OFF;
        t1 = text + GBK_HQ_OPS_TABLE_OFF + 4u;           /* entry 0 fn: op 1 */
        t2 = text + GBK_HQ_OPS_TABLE_OFF + 12u;          /* entry 1 fn: op 2 */
        g_hq_timeout_us = g_cfg.hid_query_timeout_ms * 1000u;
        g_hq_fn = text + GBK_HQ_QUERY_OFF;
        g_op_fn[0] = p.op_orig[0];
        g_op_fn[1] = p.op_orig[1];
        intr = sceKernelCpuSuspendIntr();
        /* unchanged since verification? then all three, else none */
        if ((_lw(site) == gbk_jal_word(text + GBK_HQ_QUERY_OFF) || _lw(site) == p.site_word) &&
            (_lw(t1) == p.op_orig[0] || _lw(t1) == p.op_word[0]) &&
            (_lw(t2) == p.op_orig[1] || _lw(t2) == p.op_word[1])) {
            _sw(p.op_word[0], t1);
            _sw(p.op_word[1], t2);
            _sw(p.site_word, site);
            sceKernelDcacheWritebackInvalidateRange((void *)t1, 12);
            sceKernelDcacheWritebackInvalidateRange((void *)site, 4);
            sceKernelIcacheInvalidateRange((void *)site, 4);
        } else {
            d = GBK_HQ_MISMATCH;
            p.bad_off = GBK_HQ_SITE_OFF;
        }
        sceKernelCpuResumeIntr(intr);
    }
    if (d == GBK_HQ_APPLY || d == GBK_HQ_ALREADY) {
        g_hq_installed = 1;
        g_hq_uid = (u32)m->modid;
        g_hq_text = text;
        g_hq_queue = p.queue;
        logev(GBK_L_HQ_SETUP, d | (s32)(g_cfg.hid_query_timeout_ms << 8), (s32)text);
    } else {
        logev(GBK_L_HQ_SETUP, d, (s32)(d == GBK_HQ_MISMATCH ? p.bad_off : text));
    }
}

/* Worker side: read-only reporting of the wrappers' counters and of
 * sceBSMan's packet-queue count (unconsumed packets: a late SDP answer after
 * a timeout would stay there). */
static u32 g_hq_seen_calls, g_hq_seen_done, g_hq_overdue_for, g_hq_last_q = 0xFFFFFFFFu, g_hq_q_logs;
static u32 g_op_seen_calls[2], g_op_seen_done[2], g_op_overdue_for[2];
static int hq_report(u32 now)
{
    u32 calls = g_hq_calls, done = g_hq_done, t0 = g_hq_t0, qn;
    int urgent = 0, k;
    SceModule2 *m;
    if (!g_hq_installed) return 0;
    if (calls != g_hq_seen_calls && t0) {
        g_hq_seen_calls = calls;
        logev(GBK_L_HQ_CALL, (s32)g_hq_handle, (s32)calls);
    }
    if (done != g_hq_seen_done) {
        g_hq_seen_done = done;
        g_hq_seen_calls = calls;
        /* a: Sony result (0x802F010E = timed out);  b: ms | handle << 24 */
        logev(GBK_L_HQ_RESULT, g_hq_ret, (s32)((g_hq_ms & 0x00FFFFFFu) | ((g_hq_handle & 0xFFu) << 24)));
    }
    if (t0 && calls != g_hq_overdue_for && now - t0 >= g_hq_timeout_us + 3000000u) {
        g_hq_overdue_for = calls;               /* Sony did not honour the budget */
        logev(GBK_L_HQ_OVERDUE, (s32)((now - t0) / 1000u), (s32)g_hq_handle);
        urgent = 1;
    }
    for (k = 0; k < 2; ++k) {
        u32 oc = g_op_calls[k], od = g_op_done[k], ot = g_op_t0[k];
        /* tag: op number << 28 | NULL-timeout << 27 | handle << 24 */
        u32 tag = ((u32)(k + 1) << 28) | ((g_op_null[k] ? 1u : 0u) << 27) | ((g_op_handle[k] & 7u) << 24);
        if (oc != g_op_seen_calls[k] && ot) {
            g_op_seen_calls[k] = oc;
            logev(GBK_L_HQ_OPCALL, (s32)tag, (s32)oc);
        }
        if (od != g_op_seen_done[k]) {
            g_op_seen_done[k] = od;
            g_op_seen_calls[k] = oc;
            logev(GBK_L_HQ_OPRESULT, g_op_ret[k], (s32)(tag | (g_op_ms[k] & 0x00FFFFFFu)));
        }
        if (ot && g_op_null[k] && oc != g_op_overdue_for[k] && now - ot >= g_hq_timeout_us + 3000000u) {
            g_op_overdue_for[k] = oc;
            logev(GBK_L_HQ_OVERDUE, (s32)((now - ot) / 1000u), (s32)tag);
            urgent = 1;
        }
    }
    m = find_mod("sceBSMan");
    if (g_hq_queue && m && (u32)m->modid == g_hq_uid && m->text_addr == g_hq_text) {
        qn = _lw(g_hq_queue);
        if (qn != g_hq_last_q && g_hq_q_logs < 32u) {
            g_hq_last_q = qn;
            g_hq_q_logs++;
            logev(GBK_L_HQ_QUEUE, (s32)qn, (s32)calls);
        }
    }
    return urgent;
}

/* HW24: resolve and signature-verify the sceBSMan session-flag address and
 * the direct stream-start export (gbk_asdiag_decide). Read-only; fail closed. */
static void asdiag_setup(void)
{
    SceModule2 *m = find_mod("sceBSMan");
    gbk_asdiag d;
    u32 text, hi, fg, ff;
    int r;
    if (m && g_asd_uid == (u32)m->modid && g_asd_text == m->text_addr) return;
    g_asd_valid = 0;
    g_asd_flag = g_asd_force = 0;
    g_asd_uid = g_asd_text = 0;
    if ((!g_cfg.astart_diag && !g_cfg.astart_force && !g_restart_flag_needed) || !m) return;
    text = m->text_addr;
    g_asd_uid = (u32)m->modid;
    g_asd_text = text;
    hi = text + m->text_size + m->data_size + m->bss_size;
    fg = cached_get(&g_fn_asd_gate);
    ff = cached_get(&g_fn_asd_force);
    r = gbk_asdiag_decide(g_devkit, text, m->text_size, hi, fg, ff, bsm_read, &text, &d);
    if (r == GBK_ASD_OK) {
        g_asd_flag = d.flag;
        g_asd_force = d.force;
        g_asd_valid = 1;
    }
    if (g_cfg.astart_diag || g_cfg.astart_force)
        logev(GBK_L_ASD_SETUP, r, r == GBK_ASD_OK ? (s32)d.flag : (s32)text);
}

/* HW24-h: the verified flag/force addresses are only valid while the SAME
 * sceBSMan module instance is loaded. Cheap identity check (no logging, no
 * re-verification here - safe from any thread); the worker re-runs
 * asdiag_setup() when this reports a change, which re-verifies or fails
 * closed. */
static int asdiag_live(void)
{
    SceModule2 *m = find_mod("sceBSMan");
    return g_asd_valid && m && (u32)m->modid == g_asd_uid && m->text_addr == g_asd_text;
}

static int on_module_start(SceModule2 *mod)
{
    if (mod && !g_quit) {
        /* Notify the worker only. Never wait, inspect the dialog or touch files
         * in the loader. Do not match the permanent sceUtility_Driver. */
        if (r_mode == GBR_MODE_GAME &&
            (!strcmp(mod->modname, "sceVshSDUtility_Module") ||
             !strcmp(mod->modname, "sceVshSDAuto_Module") ||
             !strcmp(mod->modname, "sceVshSDPlugin_Module")))
            ++g_game_save_epoch;
        pair_apply(mod);
        hq_install(mod);
        if (strcmp(mod->modname, "sceBSMan") == 0) asdiag_setup();
    }
    return g_prev_handler ? g_prev_handler(mod) : 0;
}

/* ------------------------------------------- impose internals (read only) */
static uint32_t imp_read(void *ctx, uint32_t off)
{
    return _lw(*(u32 *)ctx + off);
}

/* Re-verifies when impose was (re)loaded. Returns the address holding the
 * state pointer, or 0. */
static u32 imp_ptr_addr(void)
{
    SceModule2 *m = find_mod("sceImpose_Driver");
    u32 text, hi, p;
    if (!m) { g_imp_ptr = 0; return 0; }
    if (g_imp_checked && (u32)m->modid == g_imp_uid && m->text_addr == g_imp_text) return g_imp_ptr;
    text = m->text_addr;
    hi = text + m->text_size + m->data_size + m->bss_size;
    p = gbk_imp_verify(imp_read, &text, text, m->text_size, text, hi);
    g_imp_checked = 1;
    g_imp_uid = (u32)m->modid;
    g_imp_text = m->text_addr;
    g_imp_ptr = p;
    logev(GBK_L_SETUP, 1, (s32)(p ? p - text : 0));
    return p;
}

/* Reads impose's busy flag and route slot. Returns 0 on success. */
static int imp_read_state(s32 *busy, s32 *slot)
{
    u32 a = imp_ptr_addr(), st, b, s;
    if (!a) return -1;
    st = _lw(a);
    if (st < 0x88000000u || st >= 0x88400000u - 1024u || (st & 3u)) return -1;
    b = _lw(st + GBK_IMP_FIELD_BUSY);
    s = _lw(st + GBK_IMP_FIELD_SLOT);
    if (b > 1u) return -1;                   /* not the flag we verified: fail closed */
    *busy = (s32)b;
    *slot = (s32)s;
    return 0;
}

/* ---------------------------------------------------------- observation */
/* 1 state valid, 0 USB driver not loaded, -1 unknown (an error from a loaded
 * driver is NOT taken as "no USB": fail closed). */
static int usb_status(u32 *state)
{
    SceModule2 *m = find_mod(g_fn_usbstate.provider);
    int (*f)(void);
    int r;
    *state = 0;
    if (!m) return 0;
    f = (int (*)(void))cached_get(&g_fn_usbstate);
    if (!f) return -1;
    r = f();
    if (r < 0) return -1;
    *state = (u32)r;
    return 1;
}

#include "restart_runtime.inc"

static void observe(void)
{
    gbk_obs o;
    int ok, v;
    s32 busy = -1, slot = 0;
    memset(&o, 0, sizeof(o));
    o.suspended = g_suspended;
    o.resumed_at = g_resumed_at;
    o.usb_known = usb_status(&o.usb_state);
    o.btpage = find_mod("bluetooth_plugin_module") != NULL;
    o.bt_param = o.selected = o.mute = o.route_busy = -1;
    o.a2dp = -1;
    if (o.suspended) { g_obs = o; return; }
    v = getparam(IMPOSE_BT_PARAM, &ok);    if (ok) o.bt_param = v;
    v = getparam(IMPOSE_ROUTE_PARAM, &ok); if (ok) o.selected = v != 0;
    v = getparam(IMPOSE_MUTE, &ok);        if (ok && (v == 0 || v == 1)) o.mute = v;
    if (imp_read_state(&busy, &slot) == 0) { o.route_busy = busy; o.route_slot = slot; }
    if (o.bt_param == 1 && find_mod("sceBSMan")) {
        v = call0(&g_fn_a2dp, &ok);
        if (ok) { o.a2dp = v; o.a2dp_ok = 1; }
    }
    o.fns_ok = o.bt_param >= 0 && o.selected >= 0 && o.route_busy >= 0 &&
               (o.bt_param != 1 || o.a2dp_ok) && cached_get(&g_fn_setparam) != 0 &&
               cached_get(&g_fn_deselect) != 0 && cached_get(&g_fn_select) != 0;
    g_obs = o;
}

/* ------------------------------------------------------------ op thread */
static int op_thread(SceSize args, void *argp)
{
    (void)args; (void)argp;
    while (!g_quit) {
        u32 bits = 0;
        int act, r = (int)0x80000001;
        int w = sceKernelWaitEventFlag(g_evf_op, EV_OP | EV_QUIT, PSP_EVENT_WAITOR, &bits, NULL);
        if (w < 0) {                             /* never exit silently: requests would be lost */
            g_op_wait_err = w;
            sceKernelDelayThread(10000);
            continue;
        }
        if (bits & EV_QUIT) break;
        sceKernelClearEventFlag(g_evf_op, ~EV_OP);
        act = g_op_act;
        if (act == RESTART_OP_OFF || act == RESTART_OP_ON) {
            r = restart_execute(act == RESTART_OP_OFF ? GBR_ACT_OFF : GBR_ACT_ON);
        } else if (act == SPEAKER_OP) {
            r = speaker_execute();
        } else if (act == RESTART_OP_UNMUTE) {
            /* rc1: give back the mute GoBt set before a radio restart */
            int (*f)(int, int) = (int (*)(int, int))cached_get(&g_fn_setparam);
            if (f) r = f(IMPOSE_MUTE, 0);
        } else if (act == GBK_A_MUTE_ON || act == GBK_A_MUTE_OFF) {
            int (*f)(int, int) = (int (*)(int, int))cached_get(&g_fn_setparam);
            if (f) r = f(IMPOSE_MUTE, act == GBK_A_MUTE_ON);
        } else if (act == GBK_A_DESELECT) {
            int (*f)(void) = (int (*)(void))cached_get(&g_fn_deselect);
            if (f) r = f();
        } else if (act == GBK_A_SELECT) {
            int (*f)(int) = (int (*)(int))cached_get(&g_fn_select);
            if (f && g_op_arg >= 1 && g_op_arg <= 8) r = f(g_op_arg);
        } else if (act == GBK_A_ASTART) {
            /* sceBSMan CAC2C439(void): may wait for the radio without a
             * timeout; this thread then stays parked (nothing else uses it). */
            int (*f)(void) = (int (*)(void))cached_get(&g_fn_astart);
            if (f && (u32)f == cached_get(&g_fn_astart_drv)) {
                g_as_called = now_us() | 1u;
                r = f();
                g_as_returned = now_us();
            }
        } else if (act == GBK_A_AFORCE) {
            /* HW24-h: sceBSMan 3BBEBF8E - the direct command-18 stream start.
             * Same op-thread, same pending/stuck tracking as ASTART. Bound to
             * the generation it was queued for: module identity, verified
             * address and generation are re-checked here; stale work is
             * refused (GBK_AS_STALE), never executed. */
            int (*f)(void) = (int (*)(void))cached_get(&g_fn_asd_force);
            if (asdiag_live() && f && (u32)f == g_asd_force && (u32)g_op_arg == g_sess.gen) {
                g_as_called = now_us() | 1u;
                r = f();
                g_as_returned = now_us();
            } else {
                r = GBK_AS_STALE;
            }
        }
        g_op_result = r;
        g_op_state = GBK_OP_DONE;
    }
    return 0;
}

/* Only the coordinator can request an operation. In GAME the second stack
 * is unnecessary until then. Keep it for subsequent operations and never
 * try to unload a thread that may be inside the Bluetooth service. */
static int op_ready(void)
{
    SceUID id;
    if (g_quit) return 0;
    if (g_opthr >= 0) return 1;
    if (r_mode != GBR_MODE_GAME || g_suspended) return 0;
    id = sceKernelCreateThread("GOBTENHANCEDOp", op_thread, 0x60, 0x4000, 0, NULL);
    if (id < 0) return 0;
    if (g_quit || g_suspended || sceKernelStartThread(id, 0, NULL) < 0) {
        sceKernelDeleteThread(id);
        return 0;
    }
    g_opthr = id;
    return !g_quit && !g_suspended;
}

static void op_start(int act, int arg)
{
    g_op_act = act;
    g_op_arg = arg;
    if (!op_ready()) {
        g_op_result = (int)0x80000001;
        g_op_state = GBK_OP_DONE;
        return;
    }
    g_op_result = 0;
    g_op_state = GBK_OP_BUSY;
    sceKernelSetEventFlag(g_evf_op, EV_OP);
}

/* ------------------------------------------------------------ event log */
static int log_io_allowed(u32 now)
{
    u32 st = 0;
    int known;
    if (!g_cfg.event_log || g_suspended) return 0;
    if (g_resumed_at && now - g_resumed_at < GBK_RESUME_SETTLE_US) return 0;
    known = usb_status(&st);
    if (gbk_usb_unsafe(known, st)) { g_usb_clear = 0; return 0; }
    if (!g_usb_clear) { g_usb_clear = 1; g_usb_clear_since = now; }
    return now - g_usb_clear_since >= GBK_USB_SETTLE_US;
}

/* Batched: entries are written when 16 are waiting, or 2 s after the
 * connection window / refresh ended, or 10 s after the oldest entry - so a
 * whole connection usually costs one append. */
/* force: write now (audio-start experiment). Returns 1 when the queue is
 * empty afterwards. */
static int flush_log(u32 now, int busy, int force)
{
    SceUID fd;
    gbk_logent e;
    int intr, have;
    if (!g_log.count) return 1;
    if (!g_cfg.event_log || g_log_off) {
        intr = sceKernelCpuSuspendIntr();
        gbk_log_init(&g_log);
        sceKernelCpuResumeIntr(intr);
        return 0;
    }
    if (busy) g_log_quiet_since = now;
    if (!force && g_log.count < 16 && now - g_log.e[g_log.head].time < 10000000u &&
        (busy || now - g_log_quiet_since < 2000000u))
        return 0;
    if (!log_io_allowed(now)) return 0;
    fd = sceIoOpen(g_audio_log_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd < 0) return 0;
    {
        int size = sceIoLseek32(fd, 0, PSP_SEEK_END);
        if (size >= (int)LOG_ROTATE_BYTES) {          /* keep one previous file: <= ~64 KiB */
            sceIoClose(fd);
            sceIoRemove(g_audio_old_path);
            if (sceIoRename(g_audio_log_path, g_audio_old_path) >= 0) {
                logev(GBK_L_LOG_ROTATED, size, 0);
            } else if (size >= (int)LOG_MAX_BYTES) {
                g_log_off = 1;                         /* never retry I/O every tick */
                intr = sceKernelCpuSuspendIntr();
                gbk_log_init(&g_log);
                sceKernelCpuResumeIntr(intr);
                return 0;
            }
            fd = sceIoOpen(g_audio_log_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
            if (fd < 0) return 0;
        }
    }
    for (;;) {
        u32 st = 0;
        size_t n;
        int known = usb_status(&st);
        if (gbk_usb_unsafe(known, st) || g_suspended || g_quit) break;   /* re-check per line */
        intr = sceKernelCpuSuspendIntr();
        have = gbk_log_take(&g_log, &e);
        sceKernelCpuResumeIntr(intr);
        if (!have) break;
        n = gbk_log_format(&e, g_line, sizeof(g_line));
        if (sceIoWrite(fd, g_line, n) != (int)n) break;
    }
    sceIoClose(fd);
    return g_log.count == 0;
}

/* --------------------------------------------------------------- worker */
static int read_buttons(u32 *buttons)
{
    SceCtrlData pad;
    int (*peek)(SceCtrlData *, int) = (int (*)(SceCtrlData *, int))cached_get(&g_fn_ctrl);
    if (!peek) return 0;
    memset(&pad, 0, sizeof(pad));
    if (peek(&pad, 1) != 1) return 0;
    *buttons = pad.Buttons;
    return 1;
}

static s32 obs_summary(const gbk_obs *o)
{
    return (s32)(((u32)o->selected & 0xFFu) | (((u32)o->bt_param & 0xFFu) << 8) |
                 (((u32)o->route_busy & 0xFFu) << 16) | (((u32)o->mute & 0xFu) << 24) |
                 ((gbk_obs_present(o) ? 1u : 0u) << 28) |
                 ((gbk_usb_unsafe(o->usb_known, o->usb_state) ? 1u : 0u) << 29));
}

static int is_attempt_end(int ev)
{
    return ev == GBK_E_DONE_CONFIGURED || ev == GBK_E_DONE_UNCONFIGURED || ev == GBK_E_DONE_NO_DEVICE ||
           ev == GBK_E_WEDGED || ev == GBK_E_ABORT_CALL || ev == GBK_E_ABORT_COND || ev == GBK_E_STUCK;
}

static void report_rec(void)
{
    int ev = g_rec.ev;
    u32 now;
    if (ev == GBK_E_NONE) return;
    now = now_us();
    logev(ev, g_rec.ev_arg, obs_summary(&g_obs));
    if ((g_rec.trig == GBK_TRIG_AUTO || g_rec.trig == GBK_TRIG_CONNECT) && is_attempt_end(ev)) {
        gbk_sched_finished(&g_sess, now);
        if (ev == GBK_E_WEDGED || ev == GBK_E_STUCK) {          /* Sony in trouble: hands off */
            gbk_sess_backoff(&g_sess, now);
            logev(GBK_L_BACKOFF, 2, 0);
        } else if (ev != GBK_E_ABORT_COND && ev != GBK_E_DONE_CONFIGURED &&
                   gbk_sess_auto_result(&g_sess, 0, now)) {   /* success: see gbk_sess_update */
            logev(GBK_L_BACKOFF, 0, 0);
        }
    }
}

static void session_events(u32 now)
{
    int se = gbk_sess_update(&g_sess, &g_obs, now);
    if (se & GBK_SE_RESUMED) logev(GBK_L_RESUME, 0, 0);
    if (se & GBK_SE_CONNECTED)
        logev(GBK_L_CONNECTED, g_obs.a2dp, obs_summary(&g_obs) | (g_sess.hold ? (s32)0x40000000 : 0));
    if (se & GBK_SE_CONFIGURED) logev(GBK_L_CONFIGURED, g_obs.a2dp, (s32)((now - g_sess.since) / 1000u));
    if (se & GBK_SE_DISCONNECTED) logev(GBK_L_DISCONNECTED, (s32)(g_sess.last_duration / 1000u), obs_summary(&g_obs));
    if (se & GBK_SE_FAIL_DROP) logev(GBK_L_FAIL_DROP, (s32)((now - g_sess.t_end) / 1000u), (s32)g_sess.gen);
    if (se & GBK_SE_BACKOFF) logev(GBK_L_BACKOFF, 1, 0);
    if (se & GBK_SE_LOOP) logev(GBK_L_LOOP, (s32)g_sess.short_count, 0);
    if (se & GBK_SE_LOOP_CLEARED) logev(GBK_L_LOOP_CLEARED, 0, 0);
    if (se & GBK_SE_BUSY_LONG) logev(GBK_L_ROUTE_BUSY_LONG, g_obs.route_slot, obs_summary(&g_obs));
}

static void try_trigger(u32 now, int trig)
{
    int r = gbk_rec_trigger(&g_rec, &g_cfg, &g_obs, now, g_op_state, trig);
    if (trig == GBK_TRIG_MANUAL) { report_rec(); return; }
    if (r == GBK_R_OK) {
        u32 conf = g_sess.t_conf ? (g_sess.t_conf - g_sess.t_detect) / 1000u : 0xFFFFu;
        u32 ready = (g_sess.t_ready - g_sess.t_detect) / 1000u;
        gbk_sched_started(&g_sess, now);
        gbk_sess_hold(&g_sess, now + GBK_HOLD_AFTER_US);
        logev(GBK_L_REFRESH, (s32)(g_sess.gen | ((u32)trig << 24)), (s32)((now - g_sess.t_detect) / 1000u));
        /* a: first-seen offsets (ms) of stream configured | route ready (stable run start)
         * b: configured delay (ms) | detection granularity (ms): probe 50, window 25 */
        logev(GBK_L_TIMING, (s32)(((conf > 0xFFFFu ? 0xFFFFu : conf) << 16) | (ready > 0xFFFFu ? 0xFFFFu : ready)),
              (s32)((g_cfg.connect_delay_ms << 16) | (TICK_US / 1000u)));
        report_rec();
        return;
    }
    gbk_sched_refused(&g_sess, r);
    if (!g_sess.skip_reported || !g_sess.pending) {      /* one refusal line per connection */
        g_sess.skip_reported = 1;
        report_rec();
    }
}

static void sched(u32 now)
{
    int arg = 0, r;
    if (gbk_rec_active(&g_rec)) return;
    r = gbk_sched_step(&g_sess, &g_cfg, &g_obs, now, &arg);
    if (r == GBK_SCH_NEW) logev(GBK_L_SCHED, arg, (s32)g_cfg.connect_delay_ms);
    else if (r == GBK_SCH_CANCEL) logev(GBK_L_CANCEL, arg, (s32)((now - g_sess.t_detect) / 1000u));
    else if (r == GBK_SCH_SKIP && arg != GBK_WHY_DISABLED) logev(GBK_L_SKIP, arg, (s32)g_sess.gen);
    else if (r == GBK_SCH_DUE) try_trigger(now, arg);
}

/* Cheap presence probe (one side-effect-free getter) between full
 * observations, so a new connection is seen within one tick. */
static int presence_changed(void)
{
    int ok, v;
    if (g_suspended || g_obs.bt_param != 1 || !find_mod("sceBSMan")) return 0;
    v = call0(&g_fn_a2dp, &ok);
    if (!ok) return 0;
    return (v != GBK_A2DP_NONE) != (g_sess.present != 0);
}

/* --------------------------------------------- audio-start experiment */
static void astart_read(s32 *st, s32 *h)
{
    int ok, v;
    *st = *h = -1;
    if (g_suspended || g_obs.bt_param != 1 || !find_mod("sceBSMan")) return;
    v = call0(&g_fn_a2dpst, &ok);  if (ok) *st = v;
    v = call0(&g_fn_ahandle, &ok); if (ok) *h = v;
}

static s32 st_handle(s32 st, s32 h)
{
    return (s32)(((u32)st & 0xFFFFu) | ((u32)h << 16));
}

static s32 gen_trig(int trig)
{
    return (s32)((g_sess.gen & 0x00FFFFFFu) | ((u32)trig << 24));
}

/* Chord (GBK_TRIG_MANUAL) or due automatic start (GBK_TRIG_AUTO): at most
 * one call per connection generation, only when every readable precondition
 * holds. Returns GBK_AS_OK when the call was queued, else the refusal. A
 * refusal is logged (an automatic transient one once per generation: the
 * caller re-arms it); a manual press is never retried. */
static u32 g_as_skip_logged_gen = GBK_AS_NOGEN;
static int astart_request(u32 now, int trig)
{
    gbk_astart_in in;
    u32 fn;
    int why;
    observe();
    memset(&in, 0, sizeof(in));
    astart_read(&in.a2dp_state, &in.handle);
    g_as_pre_flag = 0;
    if (asdiag_live()) {                    /* HW24-h: only touch the flag while the verified module lives */
        g_as_pre_flag = _lw(g_asd_flag);
        if (g_cfg.astart_diag)
            logev(GBK_L_AS_PRE, (s32)g_as_pre_flag, st_handle(in.a2dp_state, in.handle));
    }
    fn = find_mod("sceBSMan") ? cached_get(&g_fn_astart) : 0;
    in.fn_ok = fn != 0 && fn == cached_get(&g_fn_astart_drv);
    in.op = g_op_state;
    in.rec_active = g_rec.st != GBK_S_IDLE;
    in.done = g_as.called_gen == g_sess.gen;
    in.inhibited = g_as.inhibit;
    if (trig == GBK_TRIG_MANUAL)
        logev(GBK_L_AS_REQUEST, obs_summary(&g_obs), st_handle(in.a2dp_state, in.handle));
    why = gbk_astart_check(&g_cfg, &g_obs, &in, now);
    if (why != GBK_AS_OK) {
        if (trig != GBK_TRIG_AUTO || !gbk_as_transient(why) || g_as_skip_logged_gen != g_sess.gen)
            logev(GBK_L_AS_SKIP, why, gen_trig(trig));
        if (trig == GBK_TRIG_AUTO && gbk_as_transient(why)) g_as_skip_logged_gen = g_sess.gen;
        return why;
    }
    /* No thread means no Sony call. Leave the normal bounded retry window
     * open instead of consuming this session's single audio start. */
    if (!op_ready()) return GBK_AS_OP_BUSY;
    /* a: generation | trigger << 24;  b: A2DP state | handle << 16 */
    logev(GBK_L_AS_CALL, gen_trig(trig), st_handle(in.a2dp_state, in.handle));
    gbk_as_called(&g_as, g_sess.gen, now);
    g_as_trig = trig;
    g_as_pend = 0;
    g_as_called = g_as_returned = 0;
    g_as_t0 = now_us();
    op_start(GBK_A_ASTART, 0);
    return GBK_AS_OK;
}

/* op: op-thread state sampled this tick (before the result is consumed). */
static void astart_track(u32 now, int op)
{
    if (op == GBK_OP_BUSY && (g_op_act == GBK_A_ASTART || g_op_act == GBK_A_AFORCE)) {
        u32 el = now - g_as_t0;
        if ((g_as_pend < 1 && el >= GBK_AS_PENDING1_US) || (g_as_pend < 2 && el >= GBK_AS_PENDING2_US)) {
            g_as_pend = el >= GBK_AS_PENDING2_US ? 2 : 1;
            g_as.inhibit = 1;                    /* permanent until reboot, even if it returns */
            logev(GBK_L_AS_PENDING, (s32)(el / 1000u), (s32)(g_as_called != 0));
            flush_log(now, 0, 1);                /* the worker still runs: record the hang */
        }
    } else if (op == GBK_OP_DONE && (g_op_act == GBK_A_ASTART || g_op_act == GBK_A_AFORCE)) {
        u32 el = g_as_called ? g_as_returned - g_as_called : 0;
        int trig = g_op_act == GBK_A_AFORCE ? GBK_TRIG_FORCE : g_as_trig;
        /* a: Sony result;  b: ms | trigger << 24 (bit 31: not called) */
        logev(GBK_L_AS_RESULT, g_op_result, (s32)(((el / 1000u) & 0x00FFFFFFu) | ((u32)trig << 24)) |
                                            (g_as_called ? 0 : (s32)0x80000000));
        if (asdiag_live() && g_cfg.astart_diag)
            logev(GBK_L_AS_POST, (s32)_lw(g_asd_flag), g_op_result);   /* HW24: flag after the call */
        if (g_op_act == GBK_A_ASTART) {
            /* HW24-h: bind the force to the generation the CALL belongs to */
            u32 call_gen = g_as.called_gen;
            if (gbk_as_force_ok(&g_cfg, &g_as, call_gen, g_as_pre_flag, g_op_result)) {
                /* confirmed false success (flag bit0 was set, result 0, no
                 * command sent): one direct stream-start for that generation -
                 * rejected as stale if the connection already moved on. */
                if (call_gen == g_sess.gen) {
                    gbk_as_forced(&g_as, call_gen);
                    logev(GBK_L_AS_FORCE, (s32)((call_gen & 0x00FFFFFFu) |
                                            ((u32)GBK_TRIG_FORCE << 24)), (s32)g_as_pre_flag);
                    g_as_force_pending = 1;      /* queued once the result is consumed */
                    g_as_force_gen = call_gen;
                } else {
                    logev(GBK_L_AS_SKIP, GBK_AS_STALE, (s32)((call_gen & 0x00FFFFFFu) |
                                            ((u32)GBK_TRIG_FORCE << 24)));
                }
            }
        }
        if (g_as_called && gbk_as_unexpected(g_op_result) && !g_as.auto_off) {
            g_as.auto_off = 1;                   /* unexplained error: no automatic call this boot */
            logev(GBK_L_AS_AUTO_OFF, g_op_result, (s32)g_sess.gen);
        }
    }
}

static void astart_auto(u32 now)
{
    int arg = 0, r = gbk_as_step(&g_as, &g_sess, &g_cfg, &g_obs, now, &arg);
    if (r == GBK_ASCH_DUE) {
        int why = astart_request(now, GBK_TRIG_AUTO);
        if (why != GBK_AS_OK && gbk_as_transient(why)) gbk_as_rearm(&g_as, g_sess.gen);   /* not yet */
    }
    else if (r == GBK_ASCH_SKIP) logev(GBK_L_AS_SKIP, -100 - arg, gen_trig(GBK_TRIG_AUTO));
    else if (r == GBK_ASCH_CANCEL) logev(GBK_L_AS_CANCEL, arg, gen_trig(GBK_TRIG_AUTO));
}

static int game_waiting_for_audio(void)
{
    return r_mode == GBR_MODE_GAME && !g_suspended && !g_sess.present &&
           g_obs.a2dp_ok && g_obs.a2dp == GBK_A2DP_NONE &&
           !g_as.pending && !g_as.inhibit && !gbk_rec_active(&g_rec) &&
           g_op_state == GBK_OP_IDLE && r_fsm.st == GBR_S_IDLE &&
           !g_mute.owned && !g_mute_acq && !r_mute_record &&
           /* The check for a carried mute waits for storage to settle. If
            * already unmuted, that pending check is not active recovery. */
           (!r_mute_adopt || g_obs.mute == 0) &&
           r_transition_state != AUTO_BASELINE && r_transition_state != AUTO_SETTLING;
}

static int worker(SceSize args, void *argp)
{
    u32 last_obs, now;
    int act, wait_err_reported = 0;
    u32 save_epoch = 0, pause_start = 0;
    int pause_idle = 0;
    (void)args; (void)argp;
    if (r_mode == GBR_MODE_GAME) {
        /* Let game loading proceed while the worker holds off all Bluetooth
         * activity it owns. Reboot can wake it before the hold ends. */
        SceUInt timeout = 500000u;
        int status = sceKernelWaitEventFlag(g_evf, EV_QUIT, PSP_EVENT_WAITOR, NULL, &timeout);
        if (status != WAIT_TIMEOUT_ERR || g_quit) {
            g_worker_done = 1;
            return 0;
        }
    }
    observe();
    last_obs = now_us();
    session_events(last_obs);
    astart_auto(last_obs);      /* HW23: arm the gen-0 (already connected) start at once */
    while (!g_quit) {
        u32 bits = 0;
        int observed = 0;
        int fast = gbk_sess_fast(&g_sess) || gbk_as_fast(&g_as, &g_sess, now_us());
        SceUInt to = fast ? FAST_US : TICK_US;
        int op;
        {
            int w = sceKernelWaitEventFlag(g_evf, EV_QUIT, PSP_EVENT_WAITOR, &bits, &to);
            if (w < 0 && w != WAIT_TIMEOUT_ERR && !g_quit)
                sceKernelDelayThread(fast ? FAST_US : TICK_US);   /* never spin */
        }
        if (g_quit) break;
        if (g_op_wait_err && g_op_wait_err != wait_err_reported) {
            logev(GBK_L_SETUP, -3, g_op_wait_err);
            wait_err_reported = g_op_wait_err;     /* don't flood the log on a persistent error */
        }
        now = now_us();
        /* While genuinely disconnected, let the save picker initialize.
         * One bounded pause per burst, even if a module remains resident.
         * Never postpone an active stream, mute handback or radio recovery. */
        int idle_game = game_waiting_for_audio();
        u32 notice = g_game_save_epoch;
        if (notice != save_epoch) {
            save_epoch = notice;
            if (idle_game && !pause_idle) {
                pause_idle = 1;
                pause_start = now;
                gbr_hold_init(&r_hold);
            }
        }
        if (pause_idle) {
            if (idle_game && now - pause_start < 1000000u) continue;
            pause_idle = 0;
        }
        u32 buttons = 0;
        int sampled = !g_suspended && restart_enabled() && read_buttons(&buttons);
        speaker_completion(now);
        restart_mute_tick(now);
        restart_tick(now, buttons, sampled);
        if (g_op_act == SPEAKER_OP && g_op_state != GBK_OP_IDLE) continue;
        if (restart_blocks_keeper()) continue;
        op = g_op_state;
        if (op == GBK_OP_BUSY && (g_op_act == RESTART_OP_OFF || g_op_act == RESTART_OP_ON))
            continue;
        if (fast || op == GBK_OP_DONE ||
            now - last_obs >= (gbk_rec_active(&g_rec) ? OBS_ACTIVE_US : OBS_IDLE_US) ||
            (!idle_game && !gbk_rec_active(&g_rec) && presence_changed())) {
            observe();                               /* never decide on a pre-call snapshot */
            last_obs = now;
            observed = 1;
            session_events(now);
        }
        /* rc1: the manual audio-start and route-refresh chords are retired;
         * L+R+START belongs to the radio restart alone (restart_tick). */
        astart_track(now, op);
        if (hq_report(now)) flush_log(now, 0, 1);
        if (gbk_rec_active(&g_rec)) gbk_sess_hold(&g_sess, now + GBK_HOLD_AFTER_US);
        if (observed && r_fsm.st == GBR_S_IDLE) sched(now);                    /* readiness counts distinct observations */
        if (observed) astart_auto(now);
        act = gbk_rec_step(&g_rec, &g_cfg, &g_obs, now, op, g_op_result);
        report_rec();
        if (op == GBK_OP_DONE) g_op_state = GBK_OP_IDLE;     /* result consumed */
        if (g_asd_valid && !asdiag_live()) asdiag_setup();   /* HW24-h: sceBSMan reloaded: re-verify */
        if (g_as_force_pending) {                            /* HW24-h: queue the forced start */
            g_as_force_pending = 0;
            if (asdiag_live() && g_op_state == GBK_OP_IDLE && g_as_force_gen == g_sess.gen) {
                /* re-check every readable condition at issue time before the fallback */
                gbk_astart_in fin;
                int why;
                observe();
                memset(&fin, 0, sizeof(fin));
                astart_read(&fin.a2dp_state, &fin.handle);
                fin.op = g_op_state;
                fin.rec_active = g_rec.st != GBK_S_IDLE;
                fin.inhibited = g_as.inhibit;
                why = gbk_as_force_check(&g_cfg, &g_obs, &fin, now, g_as_force_gen, g_sess.gen);
                if (why == GBK_AS_OK)
                    op_start(GBK_A_AFORCE, (int)g_as_force_gen);
                else
                    logev(GBK_L_AS_SKIP, why, (s32)((g_as_force_gen & 0x00FFFFFFu) |
                                            ((u32)GBK_TRIG_FORCE << 24)));
            } else {
                logev(GBK_L_AS_SKIP, GBK_AS_STALE, (s32)((g_as_force_gen & 0x00FFFFFFu) |
                                        ((u32)GBK_TRIG_FORCE << 24)));   /* stale work: reject */
            }
        }
        if (act != GBK_A_NONE) op_start(act, g_rec.slot);
        flush_log(now, gbk_rec_active(&g_rec) || gbk_sess_fast(&g_sess) || g_as.pending ||
                       (op == GBK_OP_BUSY && g_op_act == GBK_A_ASTART), 0);
    }
    g_worker_done = 1;
    return 0;
}

/* ------------------------------------------------------------- sysevents */
static int sysevent_handler(int ev_id, char *ev_name, void *param, int *result)
{
    u32 ev = (u32)ev_id;
    (void)ev_name; (void)param; (void)result;
    if (ev == 0x101u) g_suspended = 0;                       /* suspend cancelled */
    else if (ev >= 0x100u && ev <= 0xFFFFu) g_suspended = 1;
    else if (ev == 0x400000u) {                              /* resume completed */
        u32 t = sceKernelGetSystemTimeLow();
        g_resumed_at = t ? t : 1;
        g_suspended = 0;
    } else if (ev >= 0x10000u && ev <= 0xFFFFFFu) g_suspended = 1;
    return 0;                                                /* never vetoes */
}

/* ------------------------------------------------------------- lifecycle */
static int file_exists(const char *path)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return 0;
    sceIoClose(fd);
    return 1;
}

static void select_storage(SceSize args, const void *argp)
{
    g_storage = gbr_storage_from_args(argp, args);
}

static void load_config(void)
{
    SceUID fd;
    int n;
    gbk_config_defaults(&g_cfg);
    gbr_config_defaults(&r_cfg);
    r_cfg.enabled = 0;      /* deliberate opt-in, including when the file is missing */
    fd = sceIoOpen(g_ini_path, PSP_O_RDONLY, 0);
    g_ini_result = fd;
    if (fd < 0) { g_cfg.enabled = 0; return; }
    n = sceIoRead(fd, g_ini_buf, sizeof(g_ini_buf));
    g_ini_result = n;
    sceIoClose(fd);
    if (n > 0) {
        size_t usable = gbk_config_usable_len(g_ini_buf, (size_t)n, n == (int)sizeof(g_ini_buf));
        gbk_config_parse(&g_cfg, g_ini_buf, usable);
        gbr_config_parse(&r_cfg, g_ini_buf, usable);
        if (usable < (size_t)n) r_cfg.warn |= GBR_W_TRUNCATED;
    } else {
        g_cfg.enabled = 0;  /* a previously disabled configuration might be unreadable */
    }
}

static void quiesce(void)
{
    u32 waited = 0;
    if (g_quit) return;
    g_quit = 1;
    if (g_evf >= 0) sceKernelSetEventFlag(g_evf, EV_QUIT);
    if (g_evf_op >= 0 && g_op_state != GBK_OP_BUSY) sceKernelSetEventFlag(g_evf_op, EV_QUIT);
    while (g_worker >= 0 && !g_worker_done && waited < 30) {   /* <= 300 ms */
        sceKernelDelayThread(10000);
        waited++;
    }
}

static int start_threads(void)
{
    g_evf = sceKernelCreateEventFlag("GOBTENHANCEDEvf", 0, 0, NULL);
    if (g_evf < 0) return 0;
    g_evf_op = sceKernelCreateEventFlag("GOBTENHANCEDOpEvf", 0, 0, NULL);
    if (g_evf_op < 0 || sceKernelRegisterSysEventHandler(&g_sysevent) < 0) {
        if (g_evf_op >= 0) sceKernelDeleteEventFlag(g_evf_op);
        sceKernelDeleteEventFlag(g_evf);
        g_evf = g_evf_op = -1;
        return 0;
    }
    if (r_mode != GBR_MODE_GAME)
        g_opthr = sceKernelCreateThread("GOBTENHANCEDOp", op_thread, 0x60, 0x4000, 0, NULL);
    g_worker = sceKernelCreateThread("GOBTENHANCED", worker, 0x70, 0x2000, 0, NULL);
    if (g_worker >= 0 && (r_mode == GBR_MODE_GAME ||
            (g_opthr >= 0 && sceKernelStartThread(g_opthr, 0, NULL) >= 0))) {
        if (sceKernelStartThread(g_worker, 0, NULL) >= 0) return 1;
        if (g_opthr >= 0) {
            g_quit = 1;                              /* op thread exits on EV_QUIT */
            sceKernelSetEventFlag(g_evf_op, EV_QUIT);
            sceKernelDeleteThread(g_worker);
            g_worker = -1;
            sceKernelUnregisterSysEventHandler(&g_sysevent);
            return -1;                               /* a thread may still run: stay resident */
        }
    }
    if (g_worker >= 0) { sceKernelDeleteThread(g_worker); g_worker = -1; }
    if (g_opthr >= 0) { sceKernelDeleteThread(g_opthr); g_opthr = -1; }
    sceKernelUnregisterSysEventHandler(&g_sysevent);
    sceKernelDeleteEventFlag(g_evf_op);
    sceKernelDeleteEventFlag(g_evf);
    g_evf = g_evf_op = -1;
    return 0;
}

int module_start(SceSize args, void *argp)
{
    SceModule2 *bt;
    int threads = 0;
    g_devkit = (u32)sceKernelDevkitVersion();
    if (!gbk_supported((u32)sceKernelGetModel(), g_devkit))
        return 1;                                            /* unload, nothing done */
    r_entry_ms = restart_clock_ms();
    select_storage(args, argp);
    if (file_exists(g_disable_path)) return 1;
    load_config();
    r_mode = (u32)gbrApplicationType();
    r_apitype = (u32)gobtInitApiType();
    /* rc1 retired controls: the manual audio-start chord (audio_start_test),
     * the route-refresh chord (manual_trigger), the legacy route reopen
     * (audio_recovery) and the HW24 force/diagnostic path. Old INI lines are
     * accepted and ignored. The Keeper core gates every audio-start call on
     * audio_start_test, so it now simply follows auto_audio_start. */
    g_cfg.manual_trigger = 0;
    g_cfg.audio_recovery = 0;
    g_cfg.astart_diag = g_cfg.astart_force = 0;
    g_cfg.audio_start_test = g_cfg.auto_audio_start;
    if (!g_cfg.enabled || (!g_cfg.pairing && !g_cfg.audio_recovery && !g_cfg.audio_start_test &&
                           !g_cfg.auto_audio_start && !g_cfg.hid_query_timeout && !restart_enabled()))
        return 1;

    gbk_log_init(&g_log);
    gbk_rec_init(&g_rec);
    gbk_chord_init(&g_chord);
    gbk_sess_init(&g_sess);
    gbk_as_init(&g_as);
    logev(GBK_L_BOOT, GBK_BUILD_ID, (s32)g_devkit);
    /* a: feature bits | manual buttons << 8;  b: connect delay ms | auto_delay_s << 24 */
    logev(GBK_L_CONFIG, (s32)(g_cfg.pairing | (g_cfg.audio_recovery << 1) | (g_cfg.auto_recovery << 2) |
                              (g_cfg.manual_trigger << 3) | (g_cfg.mute_guard << 4) |
                              (g_cfg.connect_refresh << 5) | (g_cfg.audio_start_test << 6) |
                              (g_cfg.auto_audio_start << 7) | (g_cfg.buttons << 8)),
          (s32)((g_cfg.auto_audio_start ? g_cfg.auto_start_delay_ms : g_cfg.connect_delay_ms) |
                (g_cfg.auto_delay_s << 24)));

    g_restart_flag_needed = restart_enabled() || (r_cfg.enabled && r_cfg.mute);   /* rc1: mute release reads the stream flag */
    restart_init();
    asdiag_setup();
    /* Worker setup failure leaves the existing pairing and HID features independent. */
    if (g_cfg.audio_recovery || g_cfg.audio_start_test || g_cfg.auto_audio_start || restart_enabled()) {
        threads = start_threads();
        if (threads <= 0) {
            g_cfg.audio_recovery = g_cfg.audio_start_test = g_cfg.auto_audio_start = 0;
            logev(GBK_L_SETUP, -1, threads);
            if (restart_enabled() && r_cfg.diag) {
                restart_log(GBR_L_STARTUP_FAILED, threads, 0, 0);
                restart_flush(now_us(), 1);
            }
        }
    }
    if (g_cfg.hid_query_timeout) hq_install(find_mod("sceBSMan"));   /* else when it starts */
    if (!g_cfg.pairing && !g_cfg.hid_query_timeout && threads != 1) return threads < 0 ? 0 : 1;
    if (g_cfg.pairing || g_cfg.hid_query_timeout) {
        if (g_cfg.pairing) {
            bt = find_mod("bluetooth_plugin_module"); /* page already open (unusual) */
            if (bt) pair_apply(bt);
        }
        g_prev_handler = sctrlHENSetStartModuleHandler(on_module_start);
    }
    r_hooks_ms = restart_clock_ms();
    r_init_ready = 1;
    return 0;
}

int module_reboot_before(SceSize args, void *argp)
{
    (void)args; (void)argp;
    quiesce();
    return 0;
}

int module_stop(SceSize args, void *argp)
{
    (void)args; (void)argp;
    quiesce();
    /* Refuse unloading: the chained start handler stays referenced and the
     * op thread may be parked inside a Sony call. */
    return 1;
}
