/* Radio coordinator. Included by plugin.c to share its observation, file
 * safety, lifecycle and single Sony operation executor. */
#define RESTART_ROTATE_BYTES (48u * 1024u)
#define RESTART_MAX_BYTES (96u * 1024u)
#define RESTART_BOOT_LOG_US 10000000u
#define TRANSITION_WINDOW_US 25000000u
#define TRANSITION_BOOT_READY_US 6000000u
#define TRANSITION_POLL_US 250000u
#define RESTART_OP_OFF 7
#define RESTART_OP_ON 8
#define RESTART_OP_UNMUTE 9
#define MUTE_TICK_US 100000u

static gbr_config r_cfg;
static gbr_fsm r_fsm;
static gbr_hold r_hold;
static gbr_log r_log;
static gbr_obs r_obs;
static u32 r_entry_ms, r_hooks_ms, r_ready_since;
static volatile int r_init_ready;
static int r_startup_logged, r_ready, r_inherited_mute;
static volatile int r_dispatch_refusal;
static u32 r_apitype, r_start_us, r_last_flush, r_last_observe;
static u32 r_imp_uid, r_imp_text, r_imp_ptr, r_imp_get, r_imp_set;
static int r_imp_checked, r_imp_ok, r_log_off, r_header_done, r_boot_flushed, r_short_logs, r_quiet;
enum { AUTO_INACTIVE, AUTO_BASELINE, AUTO_SETTLING, AUTO_CONSUMED };
enum { AUTO_READY = 1, AUTO_FRESH, AUTO_EXPIRED, AUTO_SPEAKER, AUTO_QUEUED, AUTO_NO_TRANSITION };
static int r_transition_state, r_first_handle, r_old_handle, r_link_seen, r_link_absent;
static u32 r_first_gen, r_first_uid, r_scebs_setup_uid;
static s32 r_first_session;
static volatile int g_op_entered;
static volatile u32 g_op_t_enter, g_op_t_ret;
static int r_off_is_auto;
static char r_line[160];
/* rc1 mute ownership. g_mute is worker-owned; the op thread reports its
 * acquisition through g_mute_acq (0 = nothing new). */
static gbr_mute g_mute;
static volatile int g_mute_acq;
static int r_mute_record;          /* 1: our record is on storage, -1: removal pending */
static u32 r_mute_io_at;
static unsigned r_mute_adopt_tries;
static int r_mute_adopt = 1;       /* check the previous instance's record once */
static u32 r_mute_last;
static const char r_mute_path[] = "ef0:/seplugins/gobt/mute.state";
static int restart_mute_record_write(u32 now);
static int restart_flush(u32 now, int startup_failed);

int gbrApplicationType(void);
int gobtInitApiType(void);
char *gbrInitFileName(void);
int gbrBootFrom(void);
int gobtRtcGetCurrentTick(u64 *tick);
typedef struct { unsigned short year, month, day, hour, minute, second; unsigned int us; } gbr_dt;
int gbrRtcGetCurrentClockLocalTime(gbr_dt *dt);
char *sctrlSEGetUmdFile(void);

static u32 restart_clock_ms(void) { return (u32)((u64)sceKernelGetSystemTimeWide() / 1000u); }

static void restart_log(int code, s32 a, s32 b, s32 c)
{
    if (!r_cfg.diag) return;
    gbr_log_put(&r_log, restart_clock_ms(), code, 0, a, b, c);
}

static int imp_same_instance(void)
{
    SceModule2 *m = find_mod("sceImpose_Driver");
    return m && (u32)m->modid == r_imp_uid && m->text_addr == r_imp_text;
}

/* Verifies the loaded impose (once per module instance). Returns 1 when the
 * verified addresses may be used now. */
static int imp_setup(void)
{
    SceModule2 *m = find_mod("sceImpose_Driver");
    gbr_imp v = {0};
    u32 text, hi, fg, fs, kp;
    int r;
    if (!m) { r_imp_ok = 0; return 0; }
    if (r_imp_checked && imp_same_instance()) return r_imp_ok;
    r_imp_ok = 0;
    text = m->text_addr;
    hi = text + m->text_size + m->data_size + m->bss_size;
    fg = cached_get(&g_fn_getparam);
    fs = cached_get(&g_fn_setparam);
    r = gbr_imp_decide(g_devkit, text, m->text_size, hi, fg, fs, imp_read, &text, &v);
    if (r == GBR_IMP_OK) {
        /* GoBtKeeper's route-busy verification must agree on the same pointer */
        kp = gbk_imp_verify(imp_read, &text, text, m->text_size, text, hi);
        if (kp != v.state_ptr) { r = GBR_IMP_MISMATCH; v.bad_off = 0x2584u; }
    }
    r_imp_checked = 1;
    r_imp_uid = (u32)m->modid;
    r_imp_text = text;
    if (r == GBR_IMP_OK) {
        r_imp_ptr = v.state_ptr;
        r_imp_get = fg;
        r_imp_set = fs;
        r_imp_ok = 1;
    }
    /* SETUP what=1: result, detail = state pointer offset or first bad offset */
    restart_log(GBR_L_SETUP, 1, r, (s32)(r == GBR_IMP_OK ? v.state_ptr - text : v.bad_off));
    return r_imp_ok;
}

/* -1 unknown; else the 0/1 flag at impose state + off */
static s32 restart_imp_field(u32 off)
{
    u32 st, v;
    if (!r_imp_ok || !imp_same_instance()) return -1;
    st = _lw(r_imp_ptr);
    if (st < 0x88000000u || st >= 0x88400000u - 1024u || (st & 3u)) return -1;
    v = _lw(st + off);
    return v <= 1u ? (s32)v : -1;
}

static s32 imp_getparam_bt(void)
{
    int (*f)(int);
    int v;
    if (!r_imp_ok || !imp_same_instance() || cached_get(&g_fn_getparam) != r_imp_get) return -1;
    f = (int (*)(int))r_imp_get;
    v = f(IMPOSE_BT_PARAM);
    return (v == 0 || v == 1) ? v : -1;
}

static int st_read(u32 *bits, s32 *session)
{
    SceKernelEventFlagInfo info;
    SceUID uid;
    if (!asdiag_live()) return 0;
    uid = (SceUID)_lw(g_asd_flag);
    if (uid <= 0) return 0;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelReferEventFlagStatus(uid, &info) < 0) return 0;
    *bits = info.currentPattern;
    *session = uid;
    return 1;
}

static int usb_unsafe_now(u32 now)
{
    u32 st = 0;
    int known = usb_status(&st);
    int unsafe = gbk_usb_unsafe(known, st);
    if (unsafe) g_usb_clear = 0;
    else if (!g_usb_clear) { g_usb_clear = 1; g_usb_clear_since = now; }
    return unsafe;
}

static void restart_observe(u32 now)
{
    gbr_obs o;
    int ok, v;
    memset(&o, 0, sizeof(o));
    o.mode = r_mode;
    o.mode_ok = gbr_mode_allowed(&r_cfg, r_mode);
    o.quitting = g_quit;
    o.suspended = g_suspended || (g_resumed_at && now - g_resumed_at < GBK_RESUME_SETTLE_US);
    o.usb_unsafe = usb_unsafe_now(now);
    o.btpage = find_mod("bluetooth_plugin_module") != NULL;
    o.bt_param = o.bt_active = o.route_busy = -1;
    o.a2dp = o.astate = o.handle = o.selected = o.mute = -1;
    o.op = g_op_state;
    if (o.op == GBK_OP_DONE && g_op_act != RESTART_OP_OFF && g_op_act != RESTART_OP_ON)
        o.op = GBK_OP_BUSY;   /* Keeper owns this completion. */
    o.op_ret = g_op_result;
    o.op_entered = g_op_entered;
    o.op_ms = o.op == GBR_OP_DONE && g_op_entered ? (g_op_t_ret - g_op_t_enter) / 1000u : 0;
    if (!o.suspended && imp_setup()) {
        o.imp_ok = 1;
        o.bt_param = imp_getparam_bt();
        o.bt_active = restart_imp_field(GBR_IMP_FIELD_ACTIVE);
        o.route_busy = restart_imp_field(GBR_IMP_FIELD_BUSY);
        v = getparam(IMPOSE_ROUTE_PARAM, &ok);
        if (ok) o.selected = v != 0;
        v = getparam(IMPOSE_MUTE, &ok);
        if (ok && (v == 0 || v == 1)) o.mute = v;
        if (o.bt_param < 0 || o.bt_active < 0 || o.route_busy < 0) o.imp_ok = 0;
    }
    /* sceBSMan is only read while Bluetooth is fully on */
    if (o.bt_param == 1 && o.bt_active == 1 && find_mod("sceBSMan")) {
        v = call0(&g_fn_a2dp, &ok);
        if (ok) { o.a2dp = v; o.a2dp_ok = 1; }
        v = call0(&g_fn_a2dpst, &ok);
        if (ok) o.astate = v;
        v = call0(&g_fn_ahandle, &ok);
        if (ok) o.handle = v;
        if (!asdiag_live()) asdiag_setup();
        if (g_asd_uid != r_scebs_setup_uid) {
            r_scebs_setup_uid = g_asd_uid;
            restart_log(GBR_L_SETUP, 2, g_asd_valid ? GBK_ASD_OK : 0,
                        g_asd_valid ? (s32)(g_asd_flag - g_asd_text) : 0);
        }
        o.st_ok = st_read(&o.st_bits, &o.stream_uid);
    }
    r_obs = o;
    gbr_fsm_observe(&r_fsm, &o, now);
}

static int restart_storage_safe(u32 now, int startup_failed)
{
    if (g_suspended) return 0;
    if (g_resumed_at && now - g_resumed_at < GBK_RESUME_SETTLE_US) return 0;
    if (usb_unsafe_now(now)) return 0;
    if (g_quit && !startup_failed) return 0;
    /* The worker cannot retry a startup failure. Allow one diagnostic write
     * when USB is currently safe, without blocking startup for the settle time. */
    return startup_failed || now - g_usb_clear_since >= GBK_USB_SETTLE_US;
}

static const char *mode_name(u32 m)
{
    return m == GBR_MODE_VSH ? "VSH" : m == GBR_MODE_GAME ? "GAME" : m == GBR_MODE_POPS ? "POPS" :
           m == GBR_MODE_UPDATER ? "UPDATER" : "OTHER";
}

/* device class from the first characters (no device-name literals in the binary) */
static const char *dev_name(const char *p)
{
    if (!p) return "none";
    if (p[0] == 'e' && p[1] == 'f' && p[2] == '0') return "INTERNAL";
    if (p[0] == 'm' && p[1] == 's' && p[2] == '0') return "SD";
    if (p[0] == 'd' && p[1] == 'i' && p[2] == 's') return "disc";
    if (p[0] == 'f' && p[1] == 'l') return "firmware";
    return "other";
}

static size_t put_path(char *buf, size_t pos, size_t cap, const char *p)
{
    int i;
    if (!p) return gbr_put_str(buf, pos, cap, "-");
    for (i = 0; p[i] && i < 96 && pos + 1 < cap; ++i)
        buf[pos++] = (p[i] >= 0x20 && p[i] < 0x7F) ? p[i] : '?';
    buf[pos] = '\0';
    return pos;
}

static int write_str(SceUID fd, const char *s, size_t n)
{
    return sceIoWrite(fd, s, n) == (int)n;
}

static int write_header(SceUID fd)
{
    gbr_dt dt;
    size_t p = 0;
    char *init = gbrInitFileName(), *umd = sctrlSEGetUmdFile();
    u32 t = restart_clock_ms();
    memset(&dt, 0, sizeof(dt));
    p = gbr_put_str(r_line, p, sizeof(r_line), "=== GOBTENHANCED " GBR_VERSION_STR " RELEASE-CANDIDATE boot ");
    if (gbrRtcGetCurrentClockLocalTime(&dt) >= 0) {
        p = gbr_put_udec(r_line, p, sizeof(r_line), dt.year, 4);
        p = gbr_put_str(r_line, p, sizeof(r_line), "-");
        p = gbr_put_udec(r_line, p, sizeof(r_line), dt.month, 2);
        p = gbr_put_str(r_line, p, sizeof(r_line), "-");
        p = gbr_put_udec(r_line, p, sizeof(r_line), dt.day, 2);
        p = gbr_put_str(r_line, p, sizeof(r_line), " ");
        p = gbr_put_udec(r_line, p, sizeof(r_line), dt.hour, 2);
        p = gbr_put_str(r_line, p, sizeof(r_line), ":");
        p = gbr_put_udec(r_line, p, sizeof(r_line), dt.minute, 2);
        p = gbr_put_str(r_line, p, sizeof(r_line), ":");
        p = gbr_put_udec(r_line, p, sizeof(r_line), dt.second, 2);
    } else {
        p = gbr_put_str(r_line, p, sizeof(r_line), "(no clock)");
    }
    p = gbr_put_str(r_line, p, sizeof(r_line), " uptime=");
    p = gbr_put_udec(r_line, p, sizeof(r_line), t / 1000u, 0);
    p = gbr_put_str(r_line, p, sizeof(r_line), "s mode=");
    p = gbr_put_str(r_line, p, sizeof(r_line), mode_name(r_mode));
    p = gbr_put_str(r_line, p, sizeof(r_line), " launched_from=");
    p = gbr_put_str(r_line, p, sizeof(r_line), dev_name(umd && *umd ? umd : init));
    p = gbr_put_str(r_line, p, sizeof(r_line), " api=");
    p = gbr_put_hex(r_line, p, sizeof(r_line), r_apitype);
    p = gbr_put_str(r_line, p, sizeof(r_line), " ===\r\n");
    if (!write_str(fd, r_line, p)) return 0;
    p = gbr_put_str(r_line, 0, sizeof(r_line), "  plugin_storage=");
    p = gbr_put_str(r_line, p, sizeof(r_line),
                    g_storage == GBR_STORAGE_SD ? "SD" : "INTERNAL");
    p = gbr_put_str(r_line, p, sizeof(r_line), " path_source=");
    p = gbr_put_str(r_line, p, sizeof(r_line), g_storage == GBR_STORAGE_UNKNOWN ? "fallback" : "loader");
    p = gbr_put_str(r_line, p, sizeof(r_line), " ini=");
    p = gbr_put_str(r_line, p, sizeof(r_line), g_ini_result > 0 ? "loaded" : "defaults");
    p = gbr_put_str(r_line, p, sizeof(r_line), " ini_result=");
    p = gbr_put_hex(r_line, p, sizeof(r_line), (u32)g_ini_result);
    p = gbr_put_str(r_line, p, sizeof(r_line), " config_storage=INTERNAL");
    p = gbr_put_str(r_line, p, sizeof(r_line), "\r\n");
    if (!write_str(fd, r_line, p)) return 0;
    if (r_cfg.warn) {
        p = gbr_put_str(r_line, 0, sizeof(r_line), "  Check INI:");
        if (r_cfg.warn & GBR_W_BUTTONS) p = gbr_put_str(r_line, p, sizeof(r_line), " using L+R+START;");
        if (r_cfg.warn & GBR_W_BAD_VALUE) p = gbr_put_str(r_line, p, sizeof(r_line), " invalid setting;");
        if (r_cfg.warn & GBR_W_CLAMPED) p = gbr_put_str(r_line, p, sizeof(r_line), " value limited;");
        if (r_cfg.warn & GBR_W_UNKNOWN_KEY) p = gbr_put_str(r_line, p, sizeof(r_line), " unknown restart key;");
        if (r_cfg.warn & GBR_W_ONLY_IF) p = gbr_put_str(r_line, p, sizeof(r_line), " Bluetooth required;");
        if (r_cfg.warn & GBR_W_TRUNCATED) p = gbr_put_str(r_line, p, sizeof(r_line), " INI truncated;");
        p = gbr_put_str(r_line, p, sizeof(r_line), "\r\n");
        if (!write_str(fd, r_line, p)) return 0;
    }
    if (r_cfg.diag < 2) return 1;
    p = gbr_put_str(r_line, 0, sizeof(r_line), "  file=");
    p = put_path(r_line, p, sizeof(r_line), init);
    p = gbr_put_str(r_line, p, sizeof(r_line), "\r\n");
    if (!write_str(fd, r_line, p)) return 0;
    if (umd && *umd) {
        p = gbr_put_str(r_line, 0, sizeof(r_line), "  iso=");
        p = put_path(r_line, p, sizeof(r_line), umd);
        p = gbr_put_str(r_line, p, sizeof(r_line), "\r\n");
        if (!write_str(fd, r_line, p)) return 0;
    }
    return 1;
}

/* Writes everything queued. Returns 1 when the queue is empty afterwards. */
static int restart_flush(u32 now, int startup_failed)
{
    SceUID fd;
    gbr_ent e;
    int size;
    u32 dropped;
    if (!r_cfg.diag || (!r_log.count && r_header_done)) return 1;
    /* After the 120 s PENDING line of a call that never returned is on disk,
     * storage stays quiet, so a forced power-off cannot interrupt a write.
     * Lifted only if the call returns after all. */
    if (r_quiet && !r_fsm.stuck) r_quiet = 0;
    if (r_quiet) return 0;
    if (r_log_off || !restart_storage_safe(now, startup_failed)) return 0;
    fd = sceIoOpen(g_restart_log_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd < 0) return 0;
    size = sceIoLseek32(fd, 0, PSP_SEEK_END);
    if (size >= (int)RESTART_ROTATE_BYTES) {
        sceIoClose(fd);
        sceIoRemove(g_restart_old_path);
        if (sceIoRename(g_restart_log_path, g_restart_old_path) >= 0) {
            restart_log(GBR_L_LOG_ROTATED, size, 0, 0);
        } else if (size >= (int)RESTART_MAX_BYTES) {
            r_log_off = 1;                         /* never retry I/O every tick */
            return 0;
        }
        fd = sceIoOpen(g_restart_log_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
        if (fd < 0) return 0;
    }
    if (!r_header_done) {
        if (!write_header(fd)) { sceIoClose(fd); return 0; }
        r_header_done = 1;
    }
    dropped = r_log.dropped;
    r_log.dropped = 0;
    while (r_log.count) {
        size_t n;
        if (usb_unsafe_now(now) || g_suspended || (g_quit && !startup_failed)) break;
        e = r_log.e[r_log.head];
        n = gbr_log_format(&e, r_line, sizeof(r_line));
        if (!write_str(fd, r_line, n)) break;
        gbr_log_take(&r_log, &e);
    }
    if (dropped) {
        gbr_ent d;
        size_t n;
        memset(&d, 0, sizeof(d));
        d.t_ms = restart_clock_ms();
        d.code = GBR_L_DROPPED;
        d.a = (s32)dropped;
        n = gbr_log_format(&d, r_line, sizeof(r_line));
        write_str(fd, r_line, n);
    }
    sceIoClose(fd);
    if (r_fsm.stuck && r_fsm.pend >= 3 && r_log.count == 0) r_quiet = 1;
    return r_log.count == 0;
}



static s32 restart_mute_read(void)
{
    int ok, v = getparam(IMPOSE_MUTE, &ok);
    return ok && (v == 0 || v == 1) ? v : -1;
}

/* Op thread, immediately before Sony's OFF: set Sony's ordinary mute unless
 * the PSP is already muted, and confirm it took effect. Returns 0 when OFF
 * may proceed. Both policies require confirmed mute when requested. */
static int restart_mute_acquire(int (*set)(int, int))
{
    s32 m = restart_mute_read();
    int i, r;
    if (m == 1) {
        g_mute_acq = g_mute.owned ? GBR_ME_ALREADY_OWNED : GBR_ME_USER_MUTED;
        return 0;
    }
    if (m != 0 || r_mute_record != 1) {
        g_mute_acq = -GBR_ME_ACQUIRE_FAILED;
        return -1;
    }
    r = set(IMPOSE_MUTE, 1);
    for (i = 0; r >= 0 && i < 20 && restart_mute_read() != 1; ++i) sceKernelDelayThread(10000);
    if (r < 0 || restart_mute_read() != 1) {
        g_mute_acq = -GBR_ME_ACQUIRE_FAILED;
        return -1;
    }
    g_mute_acq = GBR_ME_ACQUIRED;
    return 0;
}

static int restart_hid_busy(void)
{
    return g_hq_t0 || g_op_t0[0] || g_op_t0[1];
}

static int restart_call_gate(void)
{
    u32 now = now_us();
    if (g_quit) return GBR_R_QUIT;
    if (g_suspended || (g_resumed_at && now - g_resumed_at < GBK_RESUME_SETTLE_US)) return GBR_R_SUSPEND;
    if (usb_unsafe_now(now)) return GBR_R_USB;
    if (find_mod("bluetooth_plugin_module")) return GBR_R_BTPAGE;
    if (!r_imp_ok || !imp_same_instance() || cached_get(&g_fn_setparam) != r_imp_set) return GBR_R_IMPOSE;
    return GBR_R_OK;
}

static int restart_off_gate(void)
{
    int why = restart_call_gate();
    if (why != GBR_R_OK) return why;
    if (restart_imp_field(GBR_IMP_FIELD_BUSY) != 0 || restart_hid_busy()) return GBR_R_ROUTE_BUSY;
    if (imp_getparam_bt() != 1 || restart_imp_field(GBR_IMP_FIELD_ACTIVE) != 1) return GBR_R_BT_INCONSISTENT;
    return GBR_R_OK;
}

static int restart_execute(int act)
{
    int r, why;
    int (*set)(int, int);
    g_op_entered = 0;
    r_dispatch_refusal = GBR_R_OK;
    g_op_t_enter = g_op_t_ret = 0;

    why = act == GBR_ACT_OFF ? restart_off_gate() : restart_call_gate();
    if (why != GBR_R_OK) {
        r_dispatch_refusal = why;
        return GBR_NC_UNVERIFIED;
    }
    set = (int (*)(int, int))r_imp_set;
    if (act == GBR_ACT_OFF) {
        if (r_off_is_auto) {
            int ok;
            u32 bits;
            s32 session;
            int connected = call0(&g_fn_a2dp, &ok);
            if (!ok || connected < 0 || !st_read(&bits, &session) || !(bits & 1u) ||
                session != r_first_session) return GBR_NC_EXTERNAL;
        }
        if (r_cfg.mute && restart_mute_acquire(set) < 0) {
            r_dispatch_refusal = GBR_R_MUTE;
            return GBR_NC_MUTE;
        }
        why = restart_off_gate();
        if (why != GBR_R_OK) {
            r_dispatch_refusal = why;
            return GBR_NC_UNVERIFIED;
        }
    } else if (imp_getparam_bt() != 0 || restart_imp_field(GBR_IMP_FIELD_ACTIVE) != 0) {
        return GBR_NC_EXTERNAL;
    }
    g_op_t_enter = now_us();
    g_op_entered = 1;
    r = set(IMPOSE_BT_PARAM, act == GBR_ACT_ON);           /* Sony call may block */
    g_op_t_ret = now_us();
    return r;
}

static int restart_enabled(void)
{
    return r_cfg.enabled && gbr_mode_allowed(&r_cfg, r_mode);
}

static int restart_blocks_keeper(void)
{
    return r_fsm.st != GBR_S_IDLE &&
           (r_fsm.st != GBR_S_MONITOR || r_fsm.on_unconfirmed ||
            r_obs.bt_param != 1 || r_obs.bt_active != 1);
}

static void restart_init(void)
{
    if (!restart_enabled()) return;
    r_start_us = now_us();
    gbr_log_init(&r_log);
    r_log.disabled = !r_cfg.diag;
    gbr_fsm_init(&r_fsm);
    gbr_hold_init(&r_hold);
    restart_log(GBR_L_BOOT, GBR_BUILD_ID, (s32)g_devkit, (s32)r_mode);
    restart_log(GBR_L_CONFIG, (s32)r_cfg.buttons, (s32)r_cfg.hold_ms, (s32)r_cfg.off_delay_ms);
    restart_log(GBR_L_CONFIG2, (s32)r_cfg.cooldown_ms, (s32)r_cfg.monitor_s,
                (s32)(r_cfg.vsh | (r_cfg.game << 1) | (r_cfg.pops << 2) | (r_cfg.diag << 4) |
                      (GBR_RADIO_AUTO_MAX << 8) | ((r_cfg.warn & 0xFFu) << 16) |
                      (((u32)gbrBootFrom() & 0xFFu) << 24)));
    /* OFF suppresses launch restarts only. ExitGame still needs the complete
     * carried-stream, USB, mute, cooldown and rate-limit checks below. */
    if (r_mode == GBR_MODE_VSH || r_cfg.auto_mode == GBR_AUTO_TRANSITION) {
        if (gbr_is_transition(r_mode, r_apitype))
            r_transition_state = AUTO_BASELINE;
        else
            restart_log(GBR_L_AUTO, AUTO_NO_TRANSITION, (s32)r_apitype, 0);
    }
}

/* Commit only after readback. A missing primary with a pending file means
 * interruption between remove and rename. Never admit an automatic attempt
 * against unknown history. Distinguish invalid data from transient I/O. */
static const char r_radio_path[] = GOBT_DIR "/radio.state";
static const char r_radio_next[] = GOBT_DIR "/radio.next";
enum { HISTORY_IO, HISTORY_MISSING, HISTORY_INVALID, HISTORY_OK };

static int restart_read_history(const char *path, u64 tick, gbr_radio_history *h)
{
    u64 record[GBR_RADIO_WORDS];
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    int size, n;
    if (fd < 0) return (u32)fd == 0x80010002u ? HISTORY_MISSING : HISTORY_IO;
    size = sceIoLseek32(fd, 0, PSP_SEEK_END);
    if (size != 16 && size != (int)sizeof(record)) {
        if (sceIoClose(fd) < 0 || size < 0 || size > (int)sizeof(record)) return HISTORY_IO;
        return HISTORY_INVALID;
    }
    n = sceIoLseek32(fd, 0, PSP_SEEK_SET) == 0 ? sceIoRead(fd, record, size) : -1;
    if (sceIoClose(fd) < 0 || n != size) return HISTORY_IO;
    return gbr_radio_read(h, record, (size_t)n / sizeof(record[0]), tick) ?
           HISTORY_OK : HISTORY_INVALID;
}

static int restart_save_history(const gbr_radio_history *h, u64 tick, int replace)
{
    u64 record[GBR_RADIO_WORDS];
    gbr_radio_history check;
    SceUID fd;
    int n;
    if (!restart_storage_safe(now_us(), 0)) return 0;
    fd = sceIoOpen(r_radio_next, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return 0;
    gbr_radio_encode(h, record);
    n = sceIoWrite(fd, record, sizeof(record));
    if (sceIoClose(fd) < 0 || n != (int)sizeof(record)) return 0;
    if (!restart_storage_safe(now_us(), 0) ||
        restart_read_history(r_radio_next, tick, &check) != HISTORY_OK ||
        check.last != h->last) return 0;
    for (unsigned i = 0; i < GBR_RADIO_AUTO_MAX; ++i)
        if (check.auto_at[i] != h->auto_at[i]) return 0;
    if (!restart_storage_safe(now_us(), 0)) return 0;
    if (replace && sceIoRemove(r_radio_path) < 0) return 0;
    return sceIoRename(r_radio_next, r_radio_path) >= 0;
}

static int restart_reserve(u32 now, int automatic)
{
    u64 tick;
    gbr_radio_history history = {0};
    int status, primary;
    if (!restart_storage_safe(now, 0) || gobtRtcGetCurrentTick(&tick) < 0 || !tick)
        return GBR_RES_UNAVAILABLE;
    status = primary = restart_read_history(r_radio_path, tick, &history);
    if (primary == HISTORY_MISSING) {
        status = restart_read_history(r_radio_next, tick, &history);
        if (status == HISTORY_OK) {
            if (!restart_storage_safe(now_us(), 0) ||
                sceIoRename(r_radio_next, r_radio_path) < 0) return GBR_RES_UNAVAILABLE;
            primary = HISTORY_OK;
        }
    }
    if (status == HISTORY_IO) return GBR_RES_UNAVAILABLE;
    if (status == HISTORY_INVALID) {
        /* Torn or future-dated record. Assume the automatic budget was full.
         * The next window expires normally, and manual recovery remains usable. */
        history.last = tick;
        for (unsigned i = 0; i < GBR_RADIO_AUTO_MAX; ++i) history.auto_at[i] = tick;
        if (!restart_save_history(&history, tick, primary != HISTORY_MISSING))
            return GBR_RES_UNAVAILABLE;
        return automatic ? GBR_RES_UNAVAILABLE : GBR_RES_OK;
    }
    status = gbr_radio_admit(&history, tick, r_cfg.cooldown_ms, automatic);
    if (status != GBR_RES_OK) return status;
    return restart_save_history(&history, tick, primary != HISTORY_MISSING) ?
           GBR_RES_OK : GBR_RES_UNAVAILABLE;
}

static void op_start(int act, int arg);
static int op_ready(void);
static void session_events(u32 now);

static void restart_submit(int act)
{
    /* Persist attempt and mute intent separately. The text log is diagnostic
     * and may be unavailable, full or rotating without affecting recovery. */
    restart_flush(now_us(), 0);
    r_fsm.flush = 0;
    op_start(act == GBR_ACT_OFF ? RESTART_OP_OFF : RESTART_OP_ON, 0);
}

static void restart_trigger(u32 now, u32 held, int automatic)
{
    int32_t detail;
    int action;
    if (gbk_rec_active(&g_rec) || g_as.inhibit || restart_hid_busy()) r_obs.op = GBK_OP_BUSY;
    if (gbr_precheck(&r_fsm, &r_cfg, &r_obs, now, &detail) == GBR_R_OK) {
        int reserved;
        if (r_cfg.mute && (r_obs.mute < 0 || (r_obs.mute == 0 &&
            (r_mute_adopt || !restart_storage_safe(now, 0))))) {
            restart_log(GBR_L_REFUSED, GBR_R_MUTE, 0, (s32)r_fsm.att);
            r_fsm.flush = 1;
            return;
        }
        /* No cooldown reservation, mute intent or radio switch without an
         * executor. A failed GAME allocation can be retried on a later hold. */
        if (!op_ready()) {
            restart_log(GBR_L_STARTUP_FAILED, -1, 0, 0);
            r_fsm.flush = 1;
            return;
        }
        reserved = restart_reserve(now, automatic);
        restart_log(GBR_L_RESERVATION, reserved, automatic, 0);
        if (reserved != GBR_RES_OK && (automatic || reserved == GBR_RES_COOLDOWN)) {
            int reason = reserved == GBR_RES_COOLDOWN ? GBR_R_COOLDOWN :
                         reserved == GBR_RES_LIMIT ? GBR_R_AUTO_RATE : GBR_R_STATE;
            restart_log(GBR_L_REFUSED, reason, 0, (s32)r_fsm.att);
            r_fsm.flush = 1;
            return;
        }
    }
    action = gbr_trigger(&r_fsm, &r_cfg, &r_obs, now, restart_clock_ms(), held, &r_log);
    if (action == GBR_ACT_OFF) {
        r_off_is_auto = automatic;
        r_old_handle = r_obs.handle;
        r_link_seen = r_link_absent = 0;
        g_mute_acq = 0;
        /* Record the intended ownership BEFORE OFF so an instance started by a
         * title transition during recovery can give the mute back. */
        if (r_cfg.mute && r_obs.mute == 0 && !g_mute.owned && r_mute_record != 1 && !r_mute_adopt) {
            int w = restart_mute_record_write(now);
            if (w) r_mute_record = 1;
            else restart_log(GBR_L_MUTE, GBR_ME_RECORD_FAILED, r_obs.mute, 0);
        }
        restart_submit(action);
    }
}

/* ------------------------------------------------------ rc1 mute ownership */
static int restart_mute_record_write(u32 now)
{
    u64 tick, rec[3];
    SceUID fd;
    int n;
    if (!restart_storage_safe(now, 0) || gobtRtcGetCurrentTick(&tick) < 0 || !tick) return 0;
    gbr_mute_record_make(rec, tick);
    fd = sceIoOpen(r_mute_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return 0;
    n = sceIoWrite(fd, rec, sizeof(rec));
    return sceIoClose(fd) >= 0 && n == (int)sizeof(rec);
}

/* Removes our record; keeps it pending (retried later) when I/O is unsafe. */
static void restart_mute_record_clear(u32 now)
{
    int r;
    if (r_mute_record == 0 || (r_mute_io_at && now - r_mute_io_at < 5000000u) ||
        !restart_storage_safe(now, 0)) return;
    r_mute_io_at = now;
    r = sceIoRemove(r_mute_path);
    if (r >= 0 || (u32)r == 0x80010002u) r_mute_record = 0;
}

/* Once per instance: a record left by the previous instance (a title
 * transition during recovery). Adopt it only while Sony's mute is still on;
 * a stale, malformed or future record is removed without touching the mute. */
static void restart_mute_adopt(u32 now)
{
    u64 tick, rec[3];
    SceUID fd;
    int n, valid;
    s32 m;
    if (r_mute_adopt_tries >= 8 || (r_mute_io_at && now - r_mute_io_at < 500000u) ||
        !restart_storage_safe(now, 0)) return;
    ++r_mute_adopt_tries;
    r_mute_io_at = now;
    fd = sceIoOpen(r_mute_path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        if ((u32)fd == 0x80010002u) r_mute_adopt = 0;
        return;
    }
    memset(rec, 0, sizeof(rec));
    /* A longer or inconsistent file cannot establish ownership. */
    n = sceIoLseek32(fd, 0, PSP_SEEK_END);
    if (n == (int)sizeof(rec) && sceIoLseek32(fd, 0, PSP_SEEK_SET) == 0)
        n = sceIoRead(fd, rec, sizeof(rec));
    else if (n == (int)sizeof(rec)) n = -1;
    if (sceIoClose(fd) < 0 || n < 0 || gobtRtcGetCurrentTick(&tick) < 0 || !tick) return;
    valid = n == (int)sizeof(rec) && gbr_mute_record_check(rec, tick) &&
            gbr_is_transition(r_mode, r_apitype);
    m = restart_mute_read();
    if (valid && m < 0) return;   /* the audio module may still be starting */
    r_mute_adopt = 0;
    r_mute_io_at = 0;
    if (valid && m == 1) {
        gbr_mute_take(&g_mute, 1);
        r_inherited_mute = 1;
        r_mute_record = 1;
        restart_log(GBR_L_MUTE, GBR_ME_INHERITED, m, 0);
    } else {
        r_mute_record = -1;                               /* remove it */
        restart_log(GBR_L_MUTE, GBR_ME_RECORD_VOID, m, valid);
    }
    r_fsm.flush = 1;
}

static void restart_mute_tick(u32 now)
{
    int acq = g_mute_acq, busy, res;
    if (acq) {                                            /* op-thread result of this attempt */
        g_mute_acq = 0;
        if (acq == GBR_ME_ACQUIRED) {
            gbr_mute_take(&g_mute, 0);
        }
        restart_log(GBR_L_MUTE, acq < 0 ? -acq : acq, restart_mute_read(), r_off_is_auto);
        if (!g_mute.owned && r_mute_record == 1) r_mute_record = -1;   /* intent not used */
        r_fsm.flush = 1;
    }
    /* A last-instant refusal can leave an unused intent record. */
    if (r_mute_record == 1 && !g_mute.owned && r_fsm.st == GBR_S_IDLE && !g_mute_acq) r_mute_record = -1;
    if (r_mute_adopt) restart_mute_adopt(now);
    if (r_mute_record < 0) restart_mute_record_clear(now);
    if (g_op_state == GBK_OP_DONE && g_op_act == RESTART_OP_UNMUTE) g_op_state = GBK_OP_IDLE;
    if (!restart_enabled() && r_fsm.flush && r_log.count) {   /* this mode has no radio tick */
        r_fsm.flush = 0;
        restart_flush(now, 0);
    }
    if (!g_mute.owned || now - r_mute_last < MUTE_TICK_US) return;
    r_mute_last = now;
    if (!restart_enabled() || now - r_last_observe >= OBS_IDLE_US) {   /* keep the readiness view fresh */
        restart_observe(now);
        r_last_observe = now;
    }
    busy = (r_fsm.st != GBR_S_IDLE && r_fsm.st != GBR_S_MONITOR) || g_op_state != GBK_OP_IDLE ||
           g_suspended || r_obs.usb_unsafe;
    res = gbr_mute_step(&g_mute, restart_mute_read(), gbr_mute_audio_ready(&r_obs), busy, now);
    if (res == GBR_MUTE_UNMUTE) {
        restart_log(GBR_L_MUTE, GBR_ME_UNMUTE_REQUEST, 1, (s32)g_mute.retries);
        op_start(RESTART_OP_UNMUTE, 0);
    } else if (res == GBR_MUTE_RELEASED || res == GBR_MUTE_RELEASED_USER) {
        restart_log(GBR_L_MUTE, res == GBR_MUTE_RELEASED ? GBR_ME_RELEASED : GBR_ME_RELEASED_USER, 0, 0);
        if (r_mute_record) r_mute_record = -1;
        restart_mute_record_clear(now);
        r_fsm.flush = 1;
    } else if (res == GBR_MUTE_RETRY) {
        restart_log(GBR_L_MUTE, GBR_ME_UNMUTE_RETRY, 1, (s32)g_mute.retries);
        r_fsm.flush = 1;
    }
}

static void restart_auto(u32 now)
{
    u32 elapsed = now - r_start_us;
    int32_t detail;
    int status;
    if (r_transition_state != AUTO_BASELINE && r_transition_state != AUTO_SETTLING) return;
    if (!r_init_ready) return;
    if (elapsed >= TRANSITION_WINDOW_US || (elapsed >= TRANSITION_BOOT_READY_US &&
                                            r_transition_state == AUTO_BASELINE)) {
        status = AUTO_EXPIRED;
    } else if (r_fsm.att || r_obs.suspended || r_obs.usb_unsafe || r_obs.btpage ||
               (r_obs.imp_ok && r_obs.bt_param == 0 && r_obs.bt_active == 0)) {
        status = AUTO_FRESH;  /* no longer a clean carried-in observation window */
    } else if (!r_obs.imp_ok || !r_obs.a2dp_ok) {
        r_ready = 0;
        return;               /* unknown is neither evidence of a device nor permission */
    } else if (!gbr_obs_configured(&r_obs)) {
        /* LoadExec rehydrates the host before it can report the carried stream.
         * The early absent/unconfigured view cannot establish a fresh link. */
        if (r_transition_state == AUTO_BASELINE) return;
        status = AUTO_FRESH;
    } else if (r_obs.handle <= 0 || !r_obs.st_ok || r_obs.astate != 1) {
        r_ready = 0;
        return;
    } else if (!(r_obs.st_bits & 1u)) {
        status = AUTO_FRESH;  /* configured audio is progressing towards its first start */
    } else if (r_transition_state == AUTO_BASELINE) {
        r_transition_state = AUTO_SETTLING;
        r_first_handle = r_obs.handle;
        r_first_gen = g_sess.gen;
        r_first_uid = g_asd_uid;
        r_first_session = r_obs.stream_uid;
        restart_log(GBR_L_AUTO, AUTO_READY, (s32)r_apitype, r_first_handle);
        r_ready_since = now;  /* the complete gate below still has to settle */
        return;
    } else if (r_first_handle != r_obs.handle || r_first_gen != g_sess.gen ||
               r_first_uid != g_asd_uid || r_first_session != r_obs.stream_uid) {
        status = AUTO_FRESH;
    } else if (g_mute.owned || r_inherited_mute) {
        status = AUTO_FRESH;  /* finish the preceding recovery instead of restarting it */
    } else if (r_obs.selected != 1 || r_obs.route_busy != 0 || r_obs.op != GBR_OP_IDLE ||
               gbk_rec_active(&g_rec) || g_as.inhibit || restart_hid_busy() ||
               (g_cfg.hid_query_timeout && !g_hq_installed)) {
        r_ready = 0;
        return;
    } else {
        if (!r_ready) {
            r_ready = 1;
            r_ready_since = now;
        }
        if (r_mute_adopt || !restart_storage_safe(now, 0) ||
            now - r_ready_since < r_cfg.settle_ms * 1000u ||
            gbr_precheck(&r_fsm, &r_cfg, &r_obs, now, &detail) != GBR_R_OK)
            return;
        if (r_cfg.mute && r_obs.mute < 0) {
            status = AUTO_SPEAKER;
        } else {
            status = AUTO_QUEUED;
            restart_log(GBR_L_AUTO_TIMING, (s32)(elapsed / 1000u),
                        (s32)((now - r_ready_since) / 1000u),
                        (s32)((now - g_usb_clear_since) / 1000u));
        }
    }
    r_transition_state = AUTO_CONSUMED;
    restart_log(GBR_L_AUTO, status, (s32)r_apitype, r_obs.handle);
    r_fsm.flush = 1;
    if (status == AUTO_QUEUED) restart_trigger(now, 0, 1);
}

#include "speaker.inc"

static void restart_tick(u32 now, u32 buttons, int sampled)
{
    u32 held_ms = 0;
    int hold, act, observed, previous_stage;
    if (!restart_enabled()) return;
    if (r_init_ready && !r_startup_logged) {
        r_startup_logged = 1;
        restart_log(GBR_L_STARTUP, (s32)r_entry_ms, (s32)r_hooks_ms, g_ini_result);
    }
    previous_stage = r_fsm.st;
    /* An unavailable sample is neither a release nor proof of a continued hold. */
    if (!sampled) r_hold.held = 0;
    hold = !sampled ? GBR_HOLD_NONE :
           gbr_hold_update(&r_hold, buttons, r_cfg.buttons, r_cfg.hold_ms * 1000u, now, &held_ms);
    observed = hold == GBR_HOLD_FIRE || r_fsm.st != GBR_S_IDLE ||
               now - r_last_observe >=
                   (r_transition_state == AUTO_BASELINE || r_transition_state == AUTO_SETTLING ?
                    TRANSITION_POLL_US : OBS_IDLE_US);
    if (observed) {
        restart_observe(now);
        r_last_observe = now;
    }
    if (hold == GBR_HOLD_FIRE) {
        r_transition_state = AUTO_CONSUMED;
        restart_trigger(now, held_ms, 0);
    } else if (hold == GBR_HOLD_SHORT && r_cfg.diag && r_short_logs < 8) {
        ++r_short_logs;
        restart_log(GBR_L_HOLD_SHORT, (s32)held_ms, (s32)r_cfg.hold_ms, 0);
    }
    if (observed) restart_auto(now);
    if (previous_stage != GBR_S_IDLE && r_fsm.st != GBR_S_IDLE) {
        if (r_fsm.st == GBR_S_MONITOR && r_obs.a2dp_ok) {
            if (!gbr_obs_present(&r_obs)) r_link_absent = 1;
            else if (!r_link_seen) {
                r_link_seen = 1;
                restart_log(GBR_L_LINK, r_old_handle, r_obs.handle, r_link_absent);
            }
        }
        if (r_obs.op == GBR_OP_DONE && !r_obs.op_entered && r_dispatch_refusal != GBR_R_OK) {
            restart_log(GBR_L_REFUSED, r_dispatch_refusal, 0, (s32)r_fsm.att);
            r_dispatch_refusal = GBR_R_OK;
        }
        act = gbr_step(&r_fsm, &r_cfg, &r_obs, now, restart_clock_ms(), &r_log);
        /* Observe host absence from OFF confirmation through the last OFF
         * sample, including the sample that dispatches ON after a 100 ms
         * delay. Host transport stop does not establish remote ACL teardown. */
        if (r_obs.bt_param == 0 && r_obs.bt_active == 0 &&
            (r_fsm.st == GBR_S_DELAY || previous_stage == GBR_S_DELAY || previous_stage == GBR_S_ON_GATE)) {
            g_obs.bt_param = 0;
            g_obs.a2dp_ok = 0;
            session_events(now);
        }
        if (r_obs.op == GBR_OP_DONE) g_op_state = GBK_OP_IDLE;
        if (act != GBR_ACT_NONE) restart_submit(act);
    }
    if (observed) speaker_sample(previous_stage, now);
    if (r_fsm.flush || (r_cfg.diag && r_log.count && now - r_last_flush >= 10000000u) ||
        (!r_boot_flushed && r_cfg.diag && now - r_start_us >= RESTART_BOOT_LOG_US &&
                        now - r_last_flush >= 2000000u)) {
        r_fsm.flush = 0;
        r_last_flush = now;
        if (restart_flush(now, 0)) r_boot_flushed = 1;
    }
}
