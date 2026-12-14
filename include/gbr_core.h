/* GoBtRestart portable core (HW30 discovery build): configuration, button
 * hold detection, impose verification, the Bluetooth restart state machine
 * and the bounded event log. Compiled into the PRX and into the host tests.
 * No PSP headers, no I/O, no globals except constant tables. */
#ifndef GBR_CORE_H
#define GBR_CORE_H

#include <stddef.h>
#include <stdint.h>

#define GBR_VERSION_STR "0.1.0-rc7"
#define GBR_BUILD_ID    0x0143u

/* PRO-B10 passes the final PRX path, including its NUL, to module_start. */
enum { GBR_STORAGE_UNKNOWN = 0, GBR_STORAGE_INTERNAL, GBR_STORAGE_SD };
int gbr_storage_from_args(const char *path, size_t args);

/* ------------------------------------------------------------------ modes */
/* sceKernelApplicationType() (InitForKernel 7233B5BC) */
#define GBR_MODE_VSH     0x100u
#define GBR_MODE_UPDATER 0x110u
#define GBR_MODE_GAME    0x200u
#define GBR_MODE_POPS    0x300u

/* ---------------------------------------------------------------- buttons */
#define GBR_BTN_SELECT   0x000001u
#define GBR_BTN_START    0x000008u
#define GBR_BTN_UP       0x000010u
#define GBR_BTN_RIGHT    0x000020u
#define GBR_BTN_DOWN     0x000040u
#define GBR_BTN_LEFT     0x000080u
#define GBR_BTN_L        0x000100u
#define GBR_BTN_R        0x000200u
#define GBR_BTN_TRIANGLE 0x001000u
#define GBR_BTN_CIRCLE   0x002000u
#define GBR_BTN_CROSS    0x004000u
#define GBR_BTN_SQUARE   0x008000u
#define GBR_BTN_HOME     0x010000u
#define GBR_BTN_VOLUP    0x100000u
#define GBR_BTN_VOLDOWN  0x200000u
#define GBR_BTN_SCREEN   0x400000u
#define GBR_BTN_NOTE     0x800000u
/* Buttons a trigger may use: d-pad, face, shoulders, START, SELECT. NOTE
 * (PRXShot tap, Sony mute/route hold), HOME, SCREEN and volume are refused. */
#define GBR_BTN_ALLOWED  0x00F3F9u
/* Buttons that must NOT be held for an exact match: allowed + system keys.
 * L+R+START (GoBtKeeper's chord) therefore never matches START alone. */
#define GBR_BTN_CONSIDER (GBR_BTN_ALLOWED | GBR_BTN_HOME | GBR_BTN_VOLUP | GBR_BTN_VOLDOWN | \
                          GBR_BTN_SCREEN | GBR_BTN_NOTE)

/* ----------------------------------------------------------------- config */
enum { GBR_AUTO_OFF, GBR_AUTO_TRANSITION };
/* rc1 defaults: automatic transition recovery, L+R+START held 3 s, 100 ms. */
#define GBR_DEFAULT_BUTTONS (GBR_BTN_L | GBR_BTN_R | GBR_BTN_START)
typedef struct {
    uint32_t enabled, auto_mode;
    uint32_t buttons;            /* restart_buttons        L+R+START */
    uint32_t hold_ms;            /* restart_hold_ms        1000..10000, 3000 */
    uint32_t off_delay_ms;       /* restart_off_delay_ms   100..60000,  100 */
    uint32_t mute;               /* restart_mute           0/1, 1: GoBt mutes the PSP during a restart */
    uint32_t cooldown_ms;        /* restart_cooldown_ms    5000..600000, 20000 */
    uint32_t only_if_bt_enabled; /* fixed 1 in this build (0 is refused, warn bit) */
    uint32_t vsh, game, pops;    /* restart_vsh / restart_game / restart_pops */
    uint32_t diag;               /* restart_diagnostic 0 off, 1 events, 2 samples and paths */
    uint32_t speaker_fallback;   /* 6.60 XMB after automatic recovery */
    uint32_t monitor_s;          /* restart_monitor_s      10..600, 120 */
    uint32_t settle_ms;          /* restart_settle_ms      0..10000, 2000 */
    uint32_t confirm_ms;         /* restart_confirm_ms     500..30000, 3000 */
    uint32_t on_gate_s;          /* restart_on_gate_s      5..600, 60 */
    uint32_t warn;               /* GBR_W_* bits: rejected / clamped / unknown keys */
} gbr_config;

enum {
    GBR_W_UNKNOWN_KEY = 1u << 0, GBR_W_BAD_VALUE = 1u << 1, GBR_W_CLAMPED = 1u << 2,
    GBR_W_BUTTONS = 1u << 3,     /* restart_buttons refused: default L+R+START used */
    GBR_W_ONLY_IF = 1u << 4,     /* restart_only_if_bt_enabled=0 refused */
    GBR_W_TRUNCATED = 1u << 5
};

void gbr_config_defaults(gbr_config *c);
void gbr_config_parse(gbr_config *c, const char *buf, size_t len);
/* "START", "L+R+START", "0x8". Returns the mask, or 0 when invalid/refused. */
uint32_t gbr_parse_buttons(const char *s, size_t n);
int gbr_mode_allowed(const gbr_config *c, uint32_t mode);
/* Positive LoadExec provenance; unknown or cold starts remain ineligible. */
int gbr_is_transition(uint32_t mode, uint32_t apitype);

/* -------------------------------------------------------- hold detection */
typedef struct { uint32_t since; uint8_t held, armed, fired, init; } gbr_hold;
enum { GBR_HOLD_NONE = 0, GBR_HOLD_FIRE = 1, GBR_HOLD_SHORT = 2 };
#define GBR_HOLD_SHORT_MIN_US 1000000u   /* a released hold this long is logged (near miss) */
void gbr_hold_init(gbr_hold *h);
/* Exact match of the considered buttons for hold_us -> FIRE once; the
 * trigger buttons must be fully released before the next FIRE (also after
 * boot: a button already held when the plugin starts never fires). */
int gbr_hold_update(gbr_hold *h, uint32_t buttons, uint32_t mask, uint32_t hold_us, uint32_t now,
                    uint32_t *held_ms);

/* ------------------------------------------------ impose verification */
#define GBR_IMP_SETPARAM_OFF 0x10D4u     /* sceImpose_driver 3C318569 */
#define GBR_IMP_GETPARAM_OFF 0x0BF8u     /* sceImpose_driver DC3BECFF */
#define GBR_IMP_FIELD_REQ    908u        /* requested Bluetooth setting (GetParam 0x800) */
#define GBR_IMP_FIELD_ACTIVE 912u        /* 1 after On's transport start, 0 after Off */
#define GBR_IMP_FIELD_BUSY   892u        /* route operation in flight (Off polls it) */
enum { GBR_IMP_OK = 1, GBR_IMP_UNSUPPORTED = -1, GBR_IMP_TOO_SMALL = -2, GBR_IMP_EXPORT = -3,
       GBR_IMP_MISMATCH = -4, GBR_IMP_RANGE = -5 };
typedef struct {
    uint32_t state_ptr;   /* live address of impose's state-block pointer */
    uint32_t bad_off;     /* word or block offset (MISMATCH) */
} gbr_imp;
/* Verifies SetParam's 0x800 branch, On, Off, the type check and GetParam's
 * 0x800 case relocation-aware against the 6.60 capture, checks that both
 * exports sit at their capture-relative offsets, decodes the state pointer
 * from Off and SetParam (must agree) and range-checks it inside the module. */
int gbr_imp_decide(uint32_t devkit, uint32_t text_addr, uint32_t text_size, uint32_t mod_hi,
                   uint32_t fn_get, uint32_t fn_set,
                   uint32_t (*read32)(void *ctx, uint32_t off), void *ctx, gbr_imp *out);

/* ------------------------------------------------------------ observation */
#define GBR_A2DP_NONE   ((int32_t)0x802F011Bu)
#define GBR_A2DP_UNCONF ((int32_t)0x802F0176u)
enum { GBR_OP_IDLE = 0, GBR_OP_BUSY = 1, GBR_OP_DONE = 2 };
/* Not-called results from GoBtRestart's op thread (never Sony codes) */
#define GBR_NC_ROUTE_BUSY ((int32_t)0x8F000001u)   /* +892 set at the last instant: Off not called */
#define GBR_NC_EXTERNAL   ((int32_t)0x8F000002u)   /* already in the target state: not called */
#define GBR_NC_UNVERIFIED ((int32_t)0x8F000003u)   /* impose changed/unverified: not called */
#define GBR_NC_QUIT       ((int32_t)0x8F000004u)   /* reboot/stop requested: not called */
#define GBR_NC_MUTE       ((int32_t)0x8F000005u)   /* mute not effective, Off not called */

typedef struct {
    uint32_t mode;        /* sceKernelApplicationType() */
    int mode_ok;          /* mode supported and enabled by config */
    int quitting;         /* module_reboot_before / module_stop seen */
    int suspended;        /* suspend in progress, or < 5 s since resume */
    int usb_unsafe;       /* USB cable/activated, or USB state unknown */
    int imp_ok;           /* impose verified, exports resolved for this instance */
    int btpage;           /* XMB Bluetooth settings page loaded */
    int32_t bt_param;     /* GetParam(0x800): 0/1, -1 unknown */
    int32_t bt_active;    /* impose +912: 0/1, -1 unknown */
    int32_t route_busy;   /* impose +892: 0/1, -1 unknown */
    int a2dp_ok;          /* sceBSMan getters read (only while Bluetooth is active) */
    int32_t a2dp;         /* D4C83F6B */
    int32_t selected;
    int32_t astate;       /* 66EF4B77 */
    int32_t handle;       /* 2784A0DB */
    int st_ok;            /* stream-session flag bits read (verified sceBSMan) */
    int32_t stream_uid;          /* verified host A2DP event flag instance */
    uint32_t st_bits;     /* bit0: Sony saw "stream started" */
    int32_t mute;         /* impose GetParam(0x8): 0/1, -1 unknown */
    /* op thread */
    int op;               /* GBR_OP_* */
    int32_t op_ret;
    int op_entered;       /* the Sony call was actually entered */
    uint32_t op_ms;       /* duration of the Sony call */
} gbr_obs;

int gbr_obs_present(const gbr_obs *o);     /* audio device known to sceBSMan */
int gbr_obs_configured(const gbr_obs *o);

/* -------------------------------------------------------------- event log */
typedef struct { uint32_t t_ms; uint16_t code, att; int32_t a, b, c; } gbr_ent;
#define GBR_LOG_MAX 64u
typedef struct { gbr_ent e[GBR_LOG_MAX]; uint32_t head, count, dropped, disabled; } gbr_log;
enum {
    GBR_L_BOOT = 1, GBR_L_CONFIG, GBR_L_CONFIG2, GBR_L_SETUP, GBR_L_HOLD_SHORT, GBR_L_TRIGGER,
    GBR_L_REFUSED, GBR_L_PRE_IMP, GBR_L_PRE_DEV, GBR_L_OFF_REQ, GBR_L_OFF_RET, GBR_L_OFF_OK,
    GBR_L_OFF_FAILED, GBR_L_DELAY, GBR_L_ON_WAIT, GBR_L_ON_REQ, GBR_L_ON_RET, GBR_L_ON_OK,
    GBR_L_ON_FAILED, GBR_L_PENDING, GBR_L_DEV_UP, GBR_L_DEV_DOWN, GBR_L_CONFIGURED, GBR_L_STREAM,
    GBR_L_BT_CHANGE, GBR_L_SAMPLE, GBR_L_RESULT, GBR_L_RESULT2, GBR_L_ABANDON, GBR_L_ODD,
    GBR_L_LOG_ROTATED, GBR_L_DROPPED, GBR_L_STARTUP_FAILED, GBR_L_AUTO, GBR_L_RESERVATION, GBR_L_LINK,
    GBR_L_MUTE, GBR_L_STARTUP, GBR_L_AUTO_TIMING, GBR_L_SPEAKER, GBR_L_DETACH, GBR_L_SLOTS, GBR_L_COUNT
};
void gbr_log_init(gbr_log *l);
void gbr_log_put(gbr_log *l, uint32_t t_ms, int code, uint32_t att, int32_t a, int32_t b, int32_t c);
int gbr_log_take(gbr_log *l, gbr_ent *out);
/* One text line incl. "\r\n". Always NUL-terminated; returns its length. */
size_t gbr_log_format(const gbr_ent *e, char *buf, size_t cap);
const char *gbr_log_name(int code);
const char *gbr_reason_name(int reason);
/* small formatting helpers (also used for the boot header) */
size_t gbr_put_str(char *buf, size_t pos, size_t cap, const char *s);
size_t gbr_put_dec(char *buf, size_t pos, size_t cap, int32_t v);
size_t gbr_put_udec(char *buf, size_t pos, size_t cap, uint32_t v, int width);
size_t gbr_put_hex(char *buf, size_t pos, size_t cap, uint32_t v);

/* ---------------------------------------------------- restart state machine */
enum {
    GBR_S_IDLE = 0, GBR_S_OFF_CALL, GBR_S_OFF_CONFIRM, GBR_S_DELAY, GBR_S_ON_GATE, GBR_S_ON_CALL,
    GBR_S_ON_CONFIRM, GBR_S_MONITOR
};
enum { GBR_ACT_NONE = 0, GBR_ACT_OFF = 1, GBR_ACT_ON = 2 };

/* refusal / wait reasons */
enum {
    GBR_R_OK = 0, GBR_R_DISABLED, GBR_R_MODE, GBR_R_BUSY, GBR_R_STUCK, GBR_R_LIMIT, GBR_R_COOLDOWN,
    GBR_R_QUIT, GBR_R_SUSPEND, GBR_R_USB, GBR_R_IMPOSE, GBR_R_BT_UNKNOWN, GBR_R_BT_OFF,
    GBR_R_BT_INCONSISTENT, GBR_R_BTPAGE, GBR_R_ROUTE_BUSY, GBR_R_UNSETTLED, GBR_R_OP_BUSY,
    GBR_R_LOG, GBR_R_AUTO_RATE, GBR_R_STATE, GBR_R_MUTE, GBR_R_COUNT
};

/* outcomes (RESULT a) */
enum {
    GBR_OUT_STARTED = 1,      /* reconnected, configured, Sony saw "stream started" */
    GBR_OUT_CONFIGURED = 2,   /* reconnected and configured, no "started" seen */
    GBR_OUT_CONNECTED = 3,    /* device back but never configured */
    GBR_OUT_NO_DEVICE = 4,    /* Bluetooth on, nothing reconnected in the window */
    GBR_OUT_BT_LOST = 5,      /* Bluetooth switched off again during monitoring */
    GBR_OUT_OFF_FAILED = 6,   /* Off returned an error: On never issued */
    GBR_OUT_OFF_UNCONFIRMED = 7, /* Off returned but impose did not report it off */
    GBR_OUT_ON_FAILED = 8,    /* On returned an error: Bluetooth left off */
    GBR_OUT_ABANDONED = 9,    /* reboot/quit or unsafe conditions before On: Bluetooth left off */
    GBR_OUT_EXTERNAL_ON = 10  /* Bluetooth was switched on by someone else during the delay */
};

#define GBR_PEND1_US   5000000u
#define GBR_PEND2_US  30000000u
#define GBR_PEND3_US 120000000u     /* last write of a pending attempt: storage quiet afterwards */
#define GBR_STARTED_HOLD_US 5000000u     /* monitor ends 5 s after "stream started" */
#define GBR_CONF_HOLD_US   15000000u     /* ... or 15 s after "configured" without a flag reading */
#define GBR_SAMPLE_US       1000000u     /* restart_diagnostic=2 sample period */

typedef struct {
    int st;
    uint32_t att;              /* attempts started this module instance */
    int in_attempt;
    uint32_t t_trig, t_call, t_ret, t_off, t_on, t_end, t_gate, t_sample;
    int pend;                  /* pending milestones logged */
    int flush;                 /* checkpoint: write the log now */
    int ever_ended;
    int stuck;                 /* a Sony call is still pending (never cleared) */
    int on_unconfirmed;
    int gate_why;
    int32_t ret;               /* result of the last Sony call (confirm stages) */
    int pre_present;           /* audio device present when the attempt started */
    /* monitor */
    int present, configured, started;
    uint32_t ms_present, ms_conf, ms_started, t_conf, t_started;
    int32_t m_a2dp;
    uint32_t m_bits;
    /* settle tracking (background observations) */
    int s_init;
    int32_t s_a2dp, s_busy, s_bt, s_act;
    uint32_t t_change;
} gbr_fsm;

void gbr_fsm_init(gbr_fsm *f);
/* Background observation (every worker observation): settle tracking. */
void gbr_fsm_observe(gbr_fsm *f, const gbr_obs *o, uint32_t now);
int gbr_precheck(const gbr_fsm *f, const gbr_config *c, const gbr_obs *o, uint32_t now, int32_t *detail);
/* A FIRE from the hold detector. Logs TRIGGER + pre-state + (refusal or
 * OFF-REQ). Returns GBR_ACT_OFF when the Off request must be submitted
 * (after the caller wrote the log: f->flush is set). */
int gbr_trigger(gbr_fsm *f, const gbr_config *c, const gbr_obs *o, uint32_t now, uint32_t now_ms,
                uint32_t held_ms, gbr_log *l);
/* Advance an attempt with a FRESH observation. Returns GBR_ACT_ON when the
 * On request must be submitted (after the log write: f->flush is set). The
 * caller resets o->op to IDLE once a DONE result was passed in. */
int gbr_step(gbr_fsm *f, const gbr_config *c, const gbr_obs *o, uint32_t now, uint32_t now_ms, gbr_log *l);
/* The OFF checkpoint could not be written: end the attempt before any
 * Sony call (REFUSED reason LOG_UNWRITABLE; Bluetooth untouched). */
void gbr_fsm_abort_off(gbr_fsm *f, uint32_t now, uint32_t now_ms, gbr_log *l);
/* Module quiesce: logs ABANDON for an attempt in progress. */
void gbr_fsm_quit(gbr_fsm *f, uint32_t now_ms, gbr_log *l);
int gbr_on_gate(const gbr_config *c, const gbr_obs *o);

/* Cross-context radio cooldown and automatic sliding window. The disk
 * record has seven timestamp words and one integrity word. */
#define GBR_RADIO_AUTO_MAX 6
#define GBR_RADIO_WORDS (GBR_RADIO_AUTO_MAX + 2)
#define GBR_RADIO_WINDOW_US UINT64_C(600000000)
typedef struct {
    uint64_t last;
    uint64_t auto_at[GBR_RADIO_AUTO_MAX];
} gbr_radio_history;
enum { GBR_RES_LIMIT = -2, GBR_RES_UNAVAILABLE = -1, GBR_RES_COOLDOWN = 0, GBR_RES_OK = 1 };
int gbr_radio_read(gbr_radio_history *h, const uint64_t *words, size_t count, uint64_t now);
int gbr_radio_admit(gbr_radio_history *h, uint64_t now, uint32_t cooldown_ms, int automatic);
void gbr_radio_encode(const gbr_radio_history *h, uint64_t words[GBR_RADIO_WORDS]);

/* ------------------------------------------------------ rc1 mute ownership
 * GoBt sets Sony's ordinary mute (impose 0x8) just before Bluetooth OFF when
 * the user had not muted, and gives it back once Bluetooth audio is usable
 * again. A user mute is never touched; a user unmute ends ownership at once. */
typedef struct {
    int owned;            /* GoBt set the mute and still holds it */
    int inherited;        /* adopted from the previous instance's record */
    int unmute_sent;      /* our unmute is outstanding, awaiting verification */
    int ready_seen;
    uint32_t ready_since, t_unmute, retries, next_try;
    int next_set;
} gbr_mute;
enum {
    GBR_MUTE_NONE = 0, GBR_MUTE_UNMUTE,       /* issue Sony's unmute now */
    GBR_MUTE_RELEASED,                         /* our unmute verified: ownership ended */
    GBR_MUTE_RELEASED_USER,                    /* mute seen off without our request */
    GBR_MUTE_RETRY                             /* our unmute did not take effect */
};
/* MUTE log events (a) */
enum {
    GBR_ME_ACQUIRED = 1, GBR_ME_USER_MUTED, GBR_ME_ACQUIRE_FAILED, GBR_ME_RELEASED, GBR_ME_RELEASED_USER,
    GBR_ME_UNMUTE_RETRY, GBR_ME_INHERITED, GBR_ME_RECORD_VOID, GBR_ME_UNMUTE_REQUEST, GBR_ME_RECORD_FAILED,
    GBR_ME_ALREADY_OWNED
};
#define GBR_MUTE_STABLE_US   1000000u    /* audio usable this long before unmuting */
#define GBR_MUTE_VERIFY_US   1000000u    /* unmute must show within this */
#define GBR_MUTE_RETRY1_US   1000000u
#define GBR_MUTE_RETRY2_US  30000000u    /* after 3 failed unmutes */
void gbr_mute_init(gbr_mute *m);
void gbr_mute_take(gbr_mute *m, int inherited);
/* Bluetooth audio is usable: transport on, device configured, Bluetooth route
 * selected, Sony saw "stream started", no route operation in flight. This is
 * the best host-side evidence; it does not prove audible output. */
int gbr_mute_audio_ready(const gbr_obs *o);
/* mute: observed 0/1/-1; busy: a restart stage before MONITOR or the shared
 * executor is busy. Never returns UNMUTE while busy or before audio was
 * continuously usable for GBR_MUTE_STABLE_US. */
int gbr_mute_step(gbr_mute *m, int32_t mute, int ready, int busy, uint32_t now);

/* Cross-instance ownership record: magic, RTC tick (us), ~tick. Written once
 * before OFF, removed at release; never written periodically or at reboot. */
#define GBR_MUTE_MAGIC      0x4554554D54424F47ull     /* "GOBTMUTE" little-endian */
#define GBR_MUTE_MAX_AGE_US (3ull * 60ull * 1000000ull)
void gbr_mute_record_make(uint64_t rec[3], uint64_t tick);
/* 1 valid and fresh, 0 invalid, stale or from the future */
int gbr_mute_record_check(const uint64_t rec[3], uint64_t now_tick);

#endif
