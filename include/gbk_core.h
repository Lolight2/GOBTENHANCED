/* GoBtKeeper portable core: everything that can be decided without the PSP.
 * Compiled both into the PRX and into the host tests (tests/test_core.c).
 * No PSP headers, no I/O, no globals. */
#ifndef GBK_CORE_H
#define GBK_CORE_H

#include <stddef.h>
#include <stdint.h>

#define GBK_VERSION_MAJOR 0
#define GBK_VERSION_MINOR 8
#define GBK_BUILD_ID      0x0801u   /* 0.8.0-rc2 (HW24 + hardening): read-only, opt-in diagnostic of the
                                     * sceBSMan session flag around audio-start calls (astart_diag), plus
                                     * an opt-in direct stream-start after a confirmed false success
                                     * (astart_force, Sony export 3BBEBF8E, signature-verified); the force
                                     * is bound to its connection generation, re-checks readiness/USB/
                                     * suspend/route and the sceBSMan module lifetime before issuing */

/* ---------------------------------------------------------------- platform */
#define GBK_MODEL_GO      4u           /* sceKernelGetModel(): PSP Go (N1000) */
#define GBK_DEVKIT_660    0x06060010u
#define GBK_DEVKIT_661    0x06060110u
int gbk_supported(uint32_t model, uint32_t devkit);

/* ------------------------------------------------------------------ config */
typedef struct {
    uint32_t enabled;         /* master switch */
    uint32_t pairing;         /* pairing compatibility (device-class filter) */
    uint32_t audio_recovery;  /* audio-route reopen (needed by auto and manual) */
    uint32_t connect_refresh; /* one muted route refresh per new connection */
    uint32_t connect_delay_ms;/* minimum delay after the connection is first seen */
    uint32_t auto_recovery;   /* also refresh a never-configured session (0.2.0 trigger) */
    uint32_t auto_delay_s;    /* how long "connected, not configured" must last */
    uint32_t manual_trigger;  /* optional button chord */
    uint32_t buttons;         /* chord (PSP_CTRL_* bits, digital buttons only) */
    uint32_t hold_ms;
    uint32_t max_per_boot;    /* reopen attempts per boot (auto + manual) */
    uint32_t cooldown_s;
    uint32_t mute_guard;      /* mute the speaker while the route is reopened */
    uint32_t event_log;       /* 0 off, 1 every event, 2 failures only (0.5.0) */
    uint32_t audio_start_test;/* manual sceBSMan CAC2C439 (chord), once per connection */
    uint32_t auto_audio_start;/* 0.4.0: automatic CAC2C439 once per genuine new connection */
    uint32_t auto_start_delay_ms; /* optional extra minimum after detection (0.5.0 default 0) */
    uint32_t hid_query_timeout;   /* 0.4.2-exp1: bound sceBSMan's HID Device-ID query (default 0) */
    uint32_t hid_query_timeout_ms;
    uint32_t astart_diag;         /* HW24: log the sceBSMan session flag around audio-start calls */
    uint32_t astart_force;        /* HW24: after a confirmed false success, one direct stream-start
                                     per generation via Sony's own export (default 0) */
} gbk_config;

#define GBK_BTN_SELECT   0x000001u
#define GBK_BTN_START    0x000008u
#define GBK_BTN_LTRIGGER 0x000100u
#define GBK_BTN_RTRIGGER 0x000200u
/* d-pad, face, shoulder, start, select. HOLD, WLAN, SCREEN, NOTE, VOL, HOME
 * are never part of the check. */
#define GBK_BTN_RELEVANT 0x00F3F9u

void gbk_config_defaults(gbk_config *c);
void gbk_config_parse(gbk_config *c, const char *buf, size_t len);
size_t gbk_config_usable_len(const char *buf, size_t n, int buffer_full);

/* --------------------------------------------------------- pairing compat */
#define GBK_PAIR_WIN_OFF   0x13D30u
#define GBK_PAIR_WIN_WORDS 19u
#define GBK_PAIR_IDX1      4u
#define GBK_PAIR_IDX2      15u
#define GBK_PAIR_ORIG1     0x240E0005u
#define GBK_PAIR_ORIG2     0x104E0003u
#define GBK_PAIR_NEW1      0x240EFFFFu
#define GBK_PAIR_NEW2      0x144E0003u

enum {
    GBK_PAIR_APPLY = 1, GBK_PAIR_ALREADY = 2,
    GBK_PAIR_UNSUPPORTED = -1, GBK_PAIR_TOO_SMALL = -2, GBK_PAIR_MISMATCH = -3
};
int gbk_pair_decide(uint32_t devkit, uint32_t text_size, const uint32_t *window);

/* ----------------------------------------------- impose route-busy flag */
/* sceImpose_Driver (6.60) keeps a "route operation in progress" flag at
 * offset 892 of its state block. It is set while impose's audio-route select
 * (+0x21EC/+0x225C) or deselect (+0x23C0/+0x2414) runs inside sceBSMan, and
 * Bluetooth-off (+0x2584) polls it every 100 ms WITHOUT a timeout. A route
 * operation blocked in sceBSMan therefore hangs every Bluetooth-off: the XMB
 * toggle, Sony's USB "disable Bluetooth" prompt and GoBtKeeper 0.1.0's
 * restart (hardware 2026-11-17). GoBtKeeper only READS the flag, after the
 * code around every use of it matched the captured 6.60 module. */
#define GBK_IMP_SIGS 6u
typedef struct { uint32_t off, n; const uint32_t *mask; } gbk_imp_sig;
extern const gbk_imp_sig gbk_imp_sigs[GBK_IMP_SIGS];
#define GBK_IMP_FIELD_BUSY 892u
/* Slot of the last Bluetooth audio route (1..8); select (+0x223C) stores it. */
#define GBK_IMP_FIELD_SLOT 888u
/* read32(ctx, text_off) returns the word at impose text + off. Returns the
 * address of impose's state-block pointer (decoded from the verified code),
 * or 0 when any word differs or the address is outside [lo, hi). */
uint32_t gbk_imp_verify(uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, uint32_t text_addr,
                        uint32_t text_size, uint32_t mod_lo, uint32_t mod_hi);

/* ------------------------------ HID Device-ID query timeout (0.4.2-exp1, HW19)
 * sceBSMan's message-16 HID handler (text +0xA128) calls the Device-ID query
 * (+0x58D8: SDP PnP 0x1200 attributes 0x0201/0x0202) at +0xA1E4 with a NULL
 * timeout. The query runs under sceBSMan's reboot mutex; when the earbuds
 * never answer, SceBSMan_W sleeps forever holding it and LoadExec's sceBSMan
 * reboot-before blocks (HW13-HW17). The query takes an in/out microsecond
 * timeout (Sony's exported sceBSMan_1238F36E passes a caller pointer through
 * the same path); expiry returns 0x802F010E after cancelling nothing pending,
 * freeing its waiter entry and unlocking both mutexes.
 * The experimental option redirects that ONE jal to gbk_hq_tramp, which
 * defines the outputs as 0/0, calls the original with a fresh per-call cell
 * and re-zeroes the outputs on failure (the handler ignores the result and
 * would otherwise read stale stack: VID/PID only select its DS3 branch).
 * Verification: five windows (633 words) of the captured 6.60 module,
 * compared relocation-aware (jal/j targets, HI16/LO16 immediates may differ
 * by the load delta; everything else exact). */
#define GBK_HQ_SITE_OFF   0xA1E4u
#define GBK_HQ_QUERY_OFF  0x58D8u
#define GBK_HQ_DELAY_WORD 0x00003821u     /* move a3,zero: the NULL timeout */
#define GBK_HQ_QUEUE_LUI_OFF 0x74D0u      /* lui v1,hi / addiu a0,v1,lo = packet queue */
#define GBK_HQ_BASE_660   0x8823FC00u     /* where the target loaded it (VSH, HW1) */
#define GBK_HQ_TIMEOUT_MIN_MS 1000u
#define GBK_HQ_TIMEOUT_MAX_MS 30000u
#define GBK_HQ_ERR_TIMEOUT ((int32_t)0x802F010Eu)
enum {
    GBK_HQ_APPLY = 1, GBK_HQ_ALREADY = 2,
    GBK_HQ_UNSUPPORTED = -1, GBK_HQ_TOO_SMALL = -2, GBK_HQ_MISMATCH = -3, GBK_HQ_TRAMP_RANGE = -4,
    GBK_HQ_QUEUE_RANGE = -5
};
uint32_t gbk_jal_word(uint32_t target);

/* ---- HW20 stage 2: sceHIDSvc's NULL-timeout requests (0.4.3-exp2).
 * After the handler registers the device (sceHIDSvc 7C5E76AB), the SceHIDSvc
 * thread calls back into sceBSMan through the HID op table (text +0xDC48,
 * 6 x {id, fn}, read live by the slot dispatchers +0x9A0C/+0x9C70), always
 * with a NULL timeout (hidsvc.prx 6.60: op 1 at +0x874, op 2 at +0x8E0):
 *   op 1 (+0xAC10) Device-ID query again (cache still empty after a failure);
 *   op 2 (+0x9CE4) HID SDP record 0x1124 (0x0201, Device ID, 0x0203, 0x0206).
 * Both run 0x882451E0 under the reboot mutex: the HW20 owner (SceHIDSvc).
 * sceHIDSvc's own failure handling: op 1 error -> VID/PID 0/0 and continue
 * (0x802F0157 = retry after 20 ms); op 2 <= 0 -> registration failure
 * (0x80310102), the handler frees the slot and closes only the HID service.
 * Ops 1 and 2 are redirected to wrappers that supply a fresh budget only
 * when the caller passes NULL; ops 3-6 are untouched. */
#define GBK_HQ_OP_IDS 6u
#define GBK_HQ_OPS_TABLE_OFF 0x0DC48u     /* must equal the generated values (redefinition check) */
#define GBK_HQ_OPS_TABLE_N 12u
typedef struct {
    uint32_t site_word;           /* jal gbk_hq_tramp */
    uint32_t op_word[2];          /* table values: op 1 / op 2 wrappers */
    uint32_t op_orig[2];          /* live original op 1 / op 2 functions */
    uint32_t queue;               /* packet queue (read-only diagnostics) */
    uint32_t bad_off;             /* word or block offset (MISMATCH) */
    uint8_t site_ours, op_ours[2], pad;
} gbk_hq_plan;
/* read32(ctx, off) = live word at text + off. Verifies stage 1 (5 windows),
 * stage 2 (4 windows + the op table) and the call site; APPLY when anything
 * is still original, ALREADY when all three words are ours. Any other state
 * (foreign value, mismatch) installs nothing. */
int gbk_hq_decide(uint32_t devkit, uint32_t text_addr, uint32_t text_size, uint32_t mod_hi,
                  uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, uint32_t tramp,
                  uint32_t op1_tramp, uint32_t op2_tramp, gbk_hq_plan *p);

/* ------------------------------------------------------------ button chord */
typedef struct { uint32_t since; uint8_t armed, held, init; } gbk_chord;
void gbk_chord_init(gbk_chord *c);
int gbk_chord_update(gbk_chord *c, uint32_t buttons, uint32_t mask, uint32_t hold_us, uint32_t now);

/* -------------------------------------------------------------- USB safety */
#define GBK_USB_ACTIVATED 0x200u
#define GBK_USB_CABLE     0x020u
/* usb_known: 1 state valid, 0 USB driver not loaded, <0 unknown/error. */
int gbk_usb_unsafe(int usb_known, uint32_t usb_state);

/* ------------------------------------------------------------ observations */
/* sceBSMan D4C83F6B (side-effect free) summarises its A2DP state block:
 *   0x802F011B  no audio device;
 *   0x802F0176  audio device connected, stream configuration never received
 *               (field 20 is set only by the radio's stream-config event);
 *   >= 0        stream configured (value = a negotiated parameter). */
#define GBK_A2DP_NONE      ((int32_t)0x802F011Bu)
#define GBK_A2DP_UNCONF    ((int32_t)0x802F0176u)

typedef struct {
    int32_t bt_param;    /* impose 0x800 (Bluetooth enabled): 1/0, <0 unknown */
    int32_t selected;    /* impose 0x1000 (Bluetooth audio route): 1/0, <0 unknown */
    int32_t route_busy;  /* impose +892: 1/0, <0 unknown */
    int32_t route_slot;  /* impose +888: last route slot (1..8 valid) */
    int32_t a2dp;        /* sceBSMan D4C83F6B raw */
    int a2dp_ok;         /* a2dp was read */
    int32_t mute;        /* impose 0x8: 1/0, <0 unknown */
    int usb_known;
    uint32_t usb_state;
    int btpage;          /* XMB Bluetooth settings page loaded */
    int suspended;
    uint32_t resumed_at; /* 0 = none */
    int fns_ok;          /* every Sony function and the busy flag are available */
} gbk_obs;

int gbk_obs_present(const gbk_obs *o);      /* audio device connected */
int gbk_obs_configured(const gbk_obs *o);   /* stream configured */
int gbk_obs_unconfigured(const gbk_obs *o); /* connected, never configured */

/* ---------------------------------------------------------- session watch */
#define GBK_SHORT_CONN_US   90000000u   /* a connection shorter than this ... */
#define GBK_LOOP_COUNT      3u          /* ... three times ... */
#define GBK_LOOP_WINDOW_US  600000000u  /* ... within 10 min = connection loop */
#define GBK_LOOP_CLEAR_US   180000000u  /* a 3-min connection clears the loop */
/* HW22: an absence shorter than this is observation flicker, not a real
 * disconnect: no disconnect is committed, no new generation opens, and any
 * armed per-connection recovery survives it. Only a committed absence (Sony
 * reported "no audio device" continuously for this long) ends the session and
 * lets the next present observation open a new generation - however short the
 * absence was (Moondrop drops last 200 ms .. 2 s). */
#define GBK_ABS_MIN_US      100000u

enum { GBK_SE_CONNECTED = 1, GBK_SE_DISCONNECTED = 2, GBK_SE_CONFIGURED = 4, GBK_SE_LOOP = 8,
       GBK_SE_LOOP_CLEARED = 16, GBK_SE_BUSY_LONG = 32, GBK_SE_RESUMED = 64, GBK_SE_BACKOFF = 128,
       GBK_SE_FAIL_DROP = 256 };

typedef struct {
    uint8_t have, present, configured, unconf, auto_done, loop, busy_reported, pad;
    uint32_t since, unconf_since, last_duration, busy_since;
    uint32_t short_count, first_short;
    uint32_t conn_id;
    uint32_t hold_until;     /* GoBtKeeper's own reopen in progress (until) */
    uint8_t hold, backoff, pad2[2];
    uint32_t fail_count, fail_first, backoff_until;
    uint32_t last_resume;    /* resumed_at seen last (a resume ends the session) */
    /* per-connection refresh scheduler */
    uint32_t gen;            /* connection generation (genuine connections only) */
    uint8_t pending, sel_seen, ready_n, refreshed, skip_reported, ok_noted, pad3[2];
    uint32_t t_detect, t_conf, t_ready, t_start, t_end;
    /* 0.4.0 audio start: evidence about how this connection came about */
    uint32_t t_gone;         /* committed absence start (0 = none / ended by resume) */
    uint32_t absent_len;     /* absence before the current connection (us; max = unknown/long) */
    uint32_t t_absent;       /* HW22: uncommitted absence start (0 = present or committed) */
    uint32_t busy_prev_len, busy_prev_end;   /* last finished impose route operation */
    uint8_t pre_busy, pad4[3]; /* a long route op was in flight when it connected */
} gbk_sess;

void gbk_sess_init(gbk_sess *s);
/* While held, a reconnect does not re-arm the automatic reopen and a drop is
 * not counted as a connection-loop drop (GoBtKeeper's own reopen disconnects
 * and reconnects the earbuds). */
void gbk_sess_hold(gbk_sess *s, uint32_t until);
/* Outcome of an automatic reopen. Two failures within GBK_LOOP_WINDOW_US
 * pause automatic reopening for GBK_BACKOFF_US; returns 1 when that starts. */
#define GBK_BACKOFF_US 1800000000u
#define GBK_HOLD_AFTER_US 10000000u
int gbk_sess_auto_result(gbk_sess *s, int ok, uint32_t now);
/* Starts the automatic-refresh backoff now (impose wedged). */
void gbk_sess_backoff(gbk_sess *s, uint32_t now);
/* Returns GBK_SE_* flags for this observation. */
int gbk_sess_update(gbk_sess *s, const gbk_obs *o, uint32_t now);
/* ------------------------------------------------- per-connection refresh
 * A genuine new connection (device appears after a committed absence, not
 * during GoBtKeeper's own refresh) opens a generation. The refresh may start
 * when BOTH hold:
 *   - now - t_detect >= connect_delay_ms             (configured minimum)
 *   - Sony ready: route on Bluetooth, impose route op idle, stream configured
 *     (or, with auto_recovery, never configured for auto_delay_s), seen in
 *     GBK_READY_SAMPLES consecutive observations at least GBK_READY_STABLE_US
 *     apart from the first.
 * It is cancelled when the device goes, the user picks the speaker,
 * Bluetooth goes off, USB appears or the PSP sleeps; skipped when Sony is not
 * ready within the timeout. At most one per generation. */
#define GBK_DELAY_MAX_MS      30000u
#define GBK_READY_SAMPLES     2u
#define GBK_READY_STABLE_US   40000u
#define GBK_READY_TIMEOUT_US  15000000u
#define GBK_FAIL_DROP_US      30000000u   /* drop this soon after a refresh = failure */
enum { GBK_SCH_NONE = 0, GBK_SCH_DUE = 1, GBK_SCH_CANCEL = 2, GBK_SCH_SKIP = 3, GBK_SCH_NEW = 4 };
enum { GBK_WHY_DISCONNECT = 1, GBK_WHY_SPEAKER = 2, GBK_WHY_USB = 3, GBK_WHY_NOT_READY = 4,
       GBK_WHY_BACKOFF = 5, GBK_WHY_BT_OFF = 6, GBK_WHY_SUSPEND = 7, GBK_WHY_REFUSED = 8,
       GBK_WHY_DISABLED = 9 };
/* Returns GBK_SCH_*; *arg receives the trigger (DUE), the reason (CANCEL/SKIP)
 * or the generation (NEW). Call once per observation, after gbk_sess_update. */
int gbk_sched_step(gbk_sess *s, const gbk_config *c, const gbk_obs *o, uint32_t now, int *arg);
void gbk_sched_started(gbk_sess *s, uint32_t now);
/* A refusal: transient ones keep the refresh pending (until the timeout). */
void gbk_sched_refused(gbk_sess *s, int refusal);
void gbk_sched_finished(gbk_sess *s, uint32_t now);
int gbk_sess_fast(const gbk_sess *s);     /* connection window: sample fast */

/* --------------------------------------------------------- reopen machine */
enum gbk_action {
    GBK_A_NONE = 0, GBK_A_MUTE_ON = 1, GBK_A_MUTE_OFF = 2, GBK_A_DESELECT = 3, GBK_A_SELECT = 4,
    GBK_A_ASTART = 5,         /* 0.3.1-exp: sceBSMan CAC2C439(), never issued by gbk_rec */
    GBK_A_AFORCE = 6          /* HW24: sceBSMan 3BBEBF8E - direct command-18 stream start */
};

enum gbk_state {
    GBK_S_IDLE = 0, GBK_S_MUTE, GBK_S_DESEL_CALL, GBK_S_DESEL_WAIT, GBK_S_PAUSE, GBK_S_SEL_CALL,
    GBK_S_SEL_WAIT, GBK_S_UNMUTE_WAIT, GBK_S_UNMUTE_CALL, GBK_S_STUCK
};

enum gbk_event {
    GBK_E_NONE = 0,
    GBK_E_START = 1, GBK_E_MUTED, GBK_E_DESELECTED, GBK_E_SELECTED, GBK_E_UNMUTED,
    GBK_E_DONE_CONFIGURED, GBK_E_DONE_UNCONFIGURED, GBK_E_DONE_NO_DEVICE,
    GBK_E_ABORT_COND, GBK_E_ABORT_CALL, GBK_E_WEDGED, GBK_E_STUCK, GBK_E_MUTE_RELEASED,
    GBK_E_MUTE_KEPT, GBK_E_UNMUTE_FAILED, GBK_E_MUTE_LEFT_ON, GBK_E_REFUSED = 32
};

enum gbk_refusal {
    GBK_R_OK = 0, GBK_R_DISABLED = -1, GBK_R_STUCK = -2, GBK_R_BUSY = -3, GBK_R_LIMIT = -4,
    GBK_R_COOLDOWN = -5, GBK_R_SUSPEND = -6, GBK_R_USB = -7, GBK_R_BT_OFF = -8,
    GBK_R_NO_DEVICE = -9, GBK_R_BTPAGE = -10, GBK_R_ROUTE_BUSY = -11, GBK_R_NO_FN = -12,
    GBK_R_MUTE_UNKNOWN = -13
};

enum { GBK_TRIG_MANUAL = 1, GBK_TRIG_AUTO = 2, GBK_TRIG_CONNECT = 3, GBK_TRIG_FORCE = 4 /* HW24 */ };
#define GBK_UNMUTE_TRIES 3u

#define GBK_RESUME_SETTLE_US 5000000u
#define GBK_USB_SETTLE_US    5000000u
#define GBK_CALL_MAX_US      10000000u   /* mute / unmute / deselect */
#define GBK_SEL_CALL_MAX_US  15000000u   /* select may connect the profile */
#define GBK_DESEL_WAIT_MAX   6000000u
#define GBK_STABLE_US        500000u
#define GBK_PAUSE_US         500000u
#define GBK_SEL_WAIT_MAX     15000000u
#define GBK_UNMUTE_DELAY_US  1000000u
#define GBK_OBS_FRESH_US     600000u     /* a state is trusted this long after entry */
#define GBK_BUSY_LONG_US     5000000u

enum gbk_op { GBK_OP_IDLE = 0, GBK_OP_BUSY = 1, GBK_OP_DONE = 2 };

typedef struct {
    int st;
    uint32_t t0, stable_since, last_end;
    uint32_t attempts;
    uint8_t issued, stable, have_end, mute_owned, wedged, trig, unmute_sent, unmute_fails;
    int32_t slot;           /* route slot passed to select (impose +888 at trigger) */
    int ev;
    int32_t ev_arg;
} gbk_rec;

void gbk_rec_init(gbk_rec *r);
int gbk_rec_trigger(gbk_rec *r, const gbk_config *c, const gbk_obs *o, uint32_t now, int op, int trig);
/* Advances the attempt and the mute guard; returns the action to start now
 * (only when op is IDLE or DONE). */
int gbk_rec_step(gbk_rec *r, const gbk_config *c, const gbk_obs *o, uint32_t now, int op, int32_t op_result);
int gbk_rec_active(const gbk_rec *r);

/* ------------------------------------------- audio-start experiment (0.3.1) */
/* sceBSMan CAC2C439 (6.60 text 0x8824BF8C, no arguments; = sceBSMan_driver
 * BAC31FE5, which impose's worker calls on event 0x100000 after a manual
 * select) starts the A2DP stream: 0x802F0172 without an audio handle,
 * 0x802F0173 when already started; otherwise a radio command and an
 * UNBOUNDED wait for its confirmation. Manual, explicitly enabled, at most
 * one call per boot, never retried. */
typedef struct {
    int32_t a2dp_state;  /* sceBSMan 66EF4B77 (halfword -9306), <0 unread */
    int32_t handle;      /* sceBSMan 2784A0DB (-9312), <0 unread */
    int fn_ok;           /* CAC2C439 resolved, inside sceBSMan, == driver BAC31FE5 */
    int op;              /* gbk_op of the op thread */
    int rec_active;      /* reopen machine active or STUCK */
    int done;            /* a call was already made for this connection generation */
    int inhibited;       /* an earlier call stayed pending (permanent until reboot) */
} gbk_astart_in;

enum gbk_astart_why {
    GBK_AS_OK = 0, GBK_AS_DISABLED = -1, GBK_AS_DONE = -2, GBK_AS_OP_BUSY = -3, GBK_AS_RECOVERY = -4,
    GBK_AS_SUSPEND = -5, GBK_AS_USB = -6, GBK_AS_BT_OFF = -7, GBK_AS_BTPAGE = -8,
    GBK_AS_NO_DEVICE = -9, GBK_AS_UNCONFIGURED = -10, GBK_AS_NOT_SELECTED = -11,
    GBK_AS_ROUTE_BUSY = -12, GBK_AS_A2DP_STATE = -13, GBK_AS_NO_HANDLE = -14, GBK_AS_NO_FN = -15,
    GBK_AS_CONFLICT = -16, GBK_AS_NO_LOG = -17 /* 0.3.1 only */, GBK_AS_LOG_IO = -18 /* 0.3.1 only */,
    GBK_AS_INHIBITED = -19,  /* an earlier call stayed pending: nothing more until reboot */
    GBK_AS_STALE = -20       /* HW24-h: the connection generation changed before the forced start */
};
#define GBK_AS_PENDING1_US  5000000u
#define GBK_AS_PENDING2_US  30000000u
int gbk_astart_check(const gbk_config *c, const gbk_obs *o, const gbk_astart_in *in, uint32_t now);

/* 0.4.0 automatic audio start: at most one call per committed connection
 * generation (gbk_sess.gen), DUE once the connection is
 *   - ready (stream configured, route on Bluetooth, impose idle and
 *     verified, Bluetooth page closed, USB safe, resume settled) for
 *     GBK_AS_STABLE_US without interruption (0.5.0: 200 ms, i.e. several
 *     25 ms observations; Sony's own manual-connect start follows its route
 *     select by ~250 ms, HW8), and
 *   - auto_start_delay_ms old (0.5.0 default 0: no fixed wait; 0.4.x used
 *     5000 ms, which was the whole HW21 recovery latency).
 * HW22 (0.6.0, Moondrop rapid reconnects): a reconnect after ANY committed
 * absence - including 200 ms .. 2 s - opens a new generation and is armed
 * like any other. Flicker is filtered one level down, in gbk_sess_update:
 * an absence shorter than GBK_ABS_MIN_US never commits, so it neither
 * opens a generation nor cancels an armed start (no repeated calls on an
 * unchanged stream). A DUE start whose request-time preconditions are not
 * met yet (A2DP state, handle, route, op thread: gbk_as_transient) is
 * re-armed, not consumed.
 * Not armed for: a long impose route operation in flight when it connected
 * (Sony's manual XMB Connect: impose then starts the stream itself - HW8),
 * or after inhibit / auto_off / the per-boot call cap.
 * Bounded while the link flaps: GBK_AS_DROP_COUNT committed connections
 * dropping within GBK_AS_DROP_US of a call escalate the required stable
 * window to GBK_AS_STABLE_LONG_US (until one connection survives
 * GBK_AS_DROP_US after its call); a flapping link then gets no call, a
 * genuinely stable one still does. Drops after a SUCCESSFUL call are not
 * treated as evidence that the call is defective, so they no longer
 * disable anything (0.5.0: auto_off=2, permanent). Hard bounds stay:
 * one call per generation, GBK_AS_PENDING_MAX_US per arm, GBK_AS_MAX_CALLS
 * per boot, inhibit on a stuck call, no overlapping calls.
 * Sony's connection-loop flag is NOT used: normal case/uncase use trips it
 * (HW7/HW8).
 * HW23 (0.7.0): generation 0 - the device was ALREADY connected when this
 * instance started (VSH restart after a game, GAME/POPS load; sceBSMan
 * persists across the transition, so no connect event is ever seen) - is
 * armed once per boot for one guarded start (`boot` flag), with an extra
 * GBK_AS_BOOT_MIN_US grace after detection so Sony's own bootstrap / stream
 * start wins the race first. The refresh scheduler still does NOT arm on
 * gen 0 (an already-working connection must not be reopened at boot).
 * Cancelled (never resumed in that generation) by a committed disconnect,
 * Bluetooth off, USB, suspend, speaker choice, a long route operation, or
 * the timeout. The Bluetooth page only defers (HW8: a silent auto reconnect
 * with it open). */
#define GBK_AS_NOGEN          0xFFFFFFFFu
#define GBK_AS_STABLE_US      200000u
#define GBK_AS_STABLE_LONG_US 3000000u   /* HW22: after GBK_AS_DROP_COUNT quick post-call drops */
#define GBK_AS_BOOT_MIN_US    1000000u   /* HW23: extra grace for the gen-0 boot arm */
#define GBK_AS_LONG_OP_US     1000000u
#define GBK_AS_PRE_WINDOW_US  2000000u
#define GBK_AS_PENDING_MAX_US 600000000u
#define GBK_AS_DROP_US        15000000u
#define GBK_AS_DROP_COUNT     3u
#define GBK_AS_MAX_CALLS      24u         /* HW22: hard per-boot cap on audio-start calls */
#define GBK_AS_DELAY_MIN_MS   0u
#define GBK_AS_DELAY_MAX_MS   30000u
typedef struct {
    uint32_t gen;          /* session generation this state follows */
    uint32_t called_gen;   /* generation of the last call (auto or manual) */
    uint32_t t_ready;
    uint32_t t_call;       /* last call (watch for a quick drop) */
    uint32_t calls;        /* HW22: calls made this boot (auto + manual) */
    uint8_t pending, ready, sel_seen, inhibit, auto_off, watch, drops, pad;
    uint8_t boot;          /* HW23: gen-0 boot arm already taken */
    uint32_t forced_gen;   /* HW24: generation of the last direct stream-start force */
} gbk_as;
enum { GBK_ASCH_NONE = 0, GBK_ASCH_DUE = 1, GBK_ASCH_CANCEL = 2, GBK_ASCH_SKIP = 3, GBK_ASCH_NEW = 4 };
enum { GBK_ASW_DISCONNECT = 1, GBK_ASW_SPEAKER = 2, GBK_ASW_USB = 3, GBK_ASW_TIMEOUT = 4,
       GBK_ASW_BT_OFF = 6, GBK_ASW_SUSPEND = 7, GBK_ASW_DONE = 9, GBK_ASW_MANUAL_INIT = 10,
       GBK_ASW_LOOP = 11 /* unused */, GBK_ASW_INHIBITED = 12, GBK_ASW_AUTO_OFF = 14,
       GBK_ASW_LIMIT = 16 };
void gbk_as_init(gbk_as *a);
/* Once per fresh observation, after gbk_sess_update. *arg: generation (NEW),
 * reason (CANCEL/SKIP). */
int gbk_as_step(gbk_as *a, const gbk_sess *s, const gbk_config *c, const gbk_obs *o, uint32_t now, int *arg);
/* A Sony return value that is neither success nor "already started". */
int gbk_as_unexpected(int32_t ret);
/* A call (automatic or manual) was issued for generation gen. */
void gbk_as_called(gbk_as *a, uint32_t gen, uint32_t now);
/* Sample at the fast rate while an automatic start is armed, for at most
 * GBK_AS_FAST_US after detection (the idle 500 ms observation period alone
 * cost ~1 s per connection once the fixed delay was gone). */
#define GBK_AS_FAST_US 30000000u
int gbk_as_fast(const gbk_as *a, const gbk_sess *s, uint32_t now);
/* gbk_astart_check reasons that only mean "not yet" for a DUE automatic start. */
int gbk_as_transient(int why);
/* Keep generation gen armed after a transient refusal (no call was made). */
void gbk_as_rearm(gbk_as *a, uint32_t gen);
/* HW24 false-success handling: CAC2C439 returns 0 without sending any command
 * when the session flag's bit0 was already set before the call. After such a
 * call, ONE direct stream-start (Sony's own export 3BBEBF8E -> command 18)
 * may be forced per generation. */
int gbk_as_force_ok(const gbk_config *c, const gbk_as *a, uint32_t gen, uint32_t pre_flag, int32_t result);
void gbk_as_forced(gbk_as *a, uint32_t gen);
/* HW24-h: pre-issue recheck for the forced direct stream start. Like
 * gbk_astart_check but the per-generation call limit does NOT apply (the force
 * is the one extra call for that same generation); the generation binding
 * (call_gen == cur_gen) and every readable safety condition (USB, suspend,
 * Bluetooth, page, device, stream, route, A2DP state, handle) do. */
int gbk_as_force_check(const gbk_config *c, const gbk_obs *o, const gbk_astart_in *in,
                       uint32_t now, uint32_t call_gen, uint32_t cur_gen);

/* HW24 signature-checked sceBSMan pointers (capture base 0x8823FC00):
 *   gate wrapper  = export D3FBC761 (capture 0x88248D64) -> jal the gate
 *   gate          = 0x88248344: polls the session event flag (word decoded
 *                   from its lui/addiu; capture 0x8824DB38) bits 7 OR;
 *                   bit0 set -> return 0, NO command sent
 *   force wrapper = export 3BBEBF8E (capture 0x88248D04) -> jal the sender
 *   sender        = 0x882483D4: sends command 18 / response 0x112 (the real
 *                   A2DP stream start) with no flag gate
 * decide() verifies all four windows relocation-aware,
 * checks the export addresses, decodes the live flag address, range-checks
 * it inside the module, and returns the wrapper to call for the force. */
#define GBK_ASD_BASE_660   0x8823FC00u
#define GBK_ASD_GATEW_OFF  0x9164u   /* capture 0x88248D64 */
#define GBK_ASD_GATE_OFF   0x8744u   /* capture 0x88248344 */
#define GBK_ASD_FORCEW_OFF 0x9104u   /* capture 0x88248D04 */
#define GBK_ASD_SEND_OFF   0x87D4u   /* capture 0x882483D4 */
enum { GBK_ASD_OK = 1, GBK_ASD_UNSUPPORTED = -1, GBK_ASD_TOO_SMALL = -2,
       GBK_ASD_MISMATCH = -3, GBK_ASD_RANGE = -4 };
typedef struct {
    uint32_t flag;    /* live address of the session event flag word (read-only) */
    uint32_t force;   /* live address of the verified direct stream-start export */
} gbk_asdiag;
int gbk_asdiag_decide(uint32_t devkit, uint32_t text_addr, uint32_t text_size, uint32_t mod_hi,
                      uint32_t fn_gate, uint32_t fn_force,
                      uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, gbk_asdiag *out);

/* event_log=2: does this entry describe a failure worth a file write? */
int gbk_log_is_failure(int32_t code, int32_t a, int32_t b);

/* --------------------------------------------------------------- event log */
#define GBK_LOG_MAX 32u
typedef struct { uint32_t time; int32_t code, a, b; } gbk_logent;
typedef struct { gbk_logent e[GBK_LOG_MAX]; uint32_t head, count, dropped; } gbk_log;

/* log-only codes beyond gbk_event */
enum {
    GBK_L_BOOT = 100, GBK_L_PAIRING = 101, GBK_L_CONFIG = 102, GBK_L_CHORD = 103, GBK_L_SETUP = 104,
    GBK_L_CONNECTED = 105, GBK_L_DISCONNECTED = 106, GBK_L_CONFIGURED = 107, GBK_L_LOOP = 108,
    GBK_L_LOOP_CLEARED = 109, GBK_L_ROUTE_BUSY_LONG = 110, GBK_L_AUTO = 111, GBK_L_BACKOFF = 112,
    GBK_L_SCHED = 113, GBK_L_REFRESH = 114, GBK_L_TIMING = 115, GBK_L_SKIP = 116, GBK_L_CANCEL = 117,
    GBK_L_RESUME = 118, GBK_L_FAIL_DROP = 119,
    /* 0.3.1-exp audio-start experiment */
    GBK_L_AS_REQUEST = 120, GBK_L_AS_SKIP = 121, GBK_L_AS_CALL = 122, GBK_L_AS_RESULT = 123,
    GBK_L_AS_PENDING = 124, GBK_L_AS_AFTER = 125, GBK_L_AS_CANCEL = 126, GBK_L_AS_AUTO_OFF = 127,
    GBK_L_LOG_ROTATED = 128,
    /* 0.4.2-exp1 HID Device-ID query timeout */
    GBK_L_HQ_SETUP = 129, GBK_L_HQ_CALL = 130, GBK_L_HQ_RESULT = 131, GBK_L_HQ_OVERDUE = 132,
    GBK_L_HQ_QUEUE = 133,
    /* 0.4.3-exp2 stage 2: sceHIDSvc op 1 / op 2 */
    GBK_L_HQ_OPCALL = 134, GBK_L_HQ_OPRESULT = 135,
    /* HW24 false-success diagnostic / forced stream start */
    GBK_L_AS_PRE = 136, GBK_L_AS_POST = 137, GBK_L_AS_FORCE = 138, GBK_L_ASD_SETUP = 139
};

void gbk_log_init(gbk_log *l);
void gbk_log_put(gbk_log *l, uint32_t time, int32_t code, int32_t a, int32_t b);
int gbk_log_take(gbk_log *l, gbk_logent *out);
size_t gbk_log_format(const gbk_logent *e, char *buf, size_t cap);
const char *gbk_event_name(int32_t code);

#endif
