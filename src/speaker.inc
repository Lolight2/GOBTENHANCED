/* XMB speaker fallback for 6.60. No radio, volume, mute or direct firmware writes.
 * Arm only at the successful end of automatic return recovery. A dropped
 * stream cannot distinguish a closed case from an out-of-range device. */
#include "fingerprint.h"
#define SPEAKER_OP 10
enum { SP_WAIT, SP_ARMED, SP_LOST, SP_QUEUE, SP_RETURN, SP_CHECK, SP_STOP };
static int sp_phase;
static u32 sp_imp, sp_bs, sp_resume, sp_since, sp_last, sp_drop, sp_clear, sp_queued;
static s32 sp_session;
static unsigned sp_samples, sp_reported;
static int sp_closed;
static s32 sp_candidate, sp_handle;
static u32 sp_ready_since;

static void speaker_note(int phase, int detail)
{
    sp_phase = phase;
    restart_log(GBR_L_SPEAKER, phase, r_obs.selected, detail);
    r_fsm.flush = 1;
}

static int speaker_identity(void)
{
    return sp_imp == r_imp_uid && sp_bs == g_asd_uid && imp_same_instance() && asdiag_live()
        && g_resumed_at == sp_resume && !g_suspended && !g_quit;
}

static u32 speaker_state(void)
{
    u32 p = _lw(r_imp_ptr);
    return p >= 0x88000000u && p < 0x88400000u - 1024u && !(p & 3u) ? p : 0;
}

static void speaker_snapshot(void)
{
    u32 p;
    if (!r_cfg.diag) return;
    p = speaker_identity() ? speaker_state() : 0;
    restart_log(GBR_L_DETACH, r_obs.handle, r_obs.astate, p ? (s32)_lw(g_asd_flag) : -1);
    restart_log(GBR_L_SLOTS, p ? (s32)_lw(p+880) : -2, p ? (s32)_lw(p+888) : -2, r_obs.mute);
}

/* Both the session and the two Sony slot fields must already be retired.
 * In this state the close wrapper rejects its old slot before command 105.
 * Require actual zero, never treat a failed session query as absence. */
static int speaker_retired(void)
{
    u32 p = speaker_state();
    return p && _lw(p+880) == 0xffffffffu && !_lw(p+888) && !_lw(p+892)
        && _lw(p+884) == 1 && !_lw(p+44) && !_lw(g_asd_flag);
}

static int speaker_code(void)
{
    SceModule2 *im = find_mod("sceImpose_Driver"), *bs = find_mod("sceBSMan");
    u32 a = r_imp_text, b = g_asd_text;
    if (!im || !bs || !speaker_identity() || im->text_size < 0xb240u ||
        cached_get(&g_fn_deselect) != a+0x4320u ||
        cached_get(&g_fn_ahandle) != b+0xc374u ||
        cached_get(&g_fn_a2dpst) != b+0xc4d8u ||
        cached_get(&g_fn_a2dp) != b+0x8c30u) return 0;
    if (!fp_check(FP_DIMP,im->text_size,a-0x88259a00u,imp_read,&a,NULL) ||
        !fp_check(FP_DBS,bs->text_size,b-GBK_ASD_BASE_660,imp_read,&b,NULL)) return 0;
    /* Check the loaded import destinations too, independently of relocation. */
    return _lw(a+0xb230) == (0x08000000u | (((b+0xc2d4u)>>2)&0x03ffffffu))
        && !_lw(a+0xb234)
        && _lw(a+0xb238) == (0x08000000u | (((b+0xc3ecu)>>2)&0x03ffffffu))
        && !_lw(a+0xb23c);
}

static int speaker_execute(void)
{
    int ok;
    int (*fn)(void);
    if (!speaker_code()) return -101;
    fn = (int (*)(void))cached_get(&g_fn_deselect);
    if (!fn || (u32)fn != r_imp_text+0x4320u || restart_off_gate() != GBR_R_OK ||
        getparam(IMPOSE_ROUTE_PARAM,&ok) != 1 || !ok || restart_mute_read() != 0 ||
        call0(&g_fn_a2dp,&ok) != GBR_A2DP_NONE || !ok ||
        call0(&g_fn_a2dpst,&ok) != 0 || !ok ||
        call0(&g_fn_ahandle,&ok) != 0 || !ok ||
        !speaker_identity() || now_us()-sp_queued > 250000u ||
        !speaker_retired() || g_suspended || g_quit) return -102;
    return fn(); /* Negative invalid-slot return is expected. Check selection separately. */
}

static void speaker_completion(u32 now)
{
    if (g_op_state != GBK_OP_DONE || g_op_act != SPEAKER_OP) return;
    restart_log(GBR_L_SPEAKER, SP_RETURN, -1, g_op_result);
    /* This is the detached return observed on S1 hardware. A refusal or
     * unexpected result cannot authorize another attempt. */
    sp_closed = (u32)g_op_result == 0x802f0101u;
    sp_phase = SP_RETURN;
    r_fsm.flush = 1;
    g_op_state = GBK_OP_IDLE;
    sp_last = now;
}

/* SP_CHECK is passive. Never select Bluetooth, retry a failed deselect, or
 * reuse time from the previous loss. Require a different live Sony stream
 * even if the device has reused its slot. Keep the original XMB deadline. */
static void speaker_reconnect(u32 now)
{
    if (!gbr_mute_audio_ready(&r_obs) || r_obs.astate != 1 || r_obs.handle <= 0 ||
        r_obs.stream_uid <= 0 || r_obs.stream_uid == sp_session ||
        restart_hid_busy() || g_as.pending || gbk_rec_active(&g_rec)) {
        sp_candidate = 0;
        return;
    }
    if (sp_candidate != r_obs.stream_uid || sp_handle != r_obs.handle) {
        sp_candidate = r_obs.stream_uid;
        sp_handle = r_obs.handle;
        sp_ready_since = now;
        return;
    }
    if (now-sp_ready_since < 2000000u) return;
    sp_session = sp_candidate;
    sp_candidate = 0;
    sp_samples = 0;
    speaker_note(SP_ARMED, sp_session);
    speaker_snapshot();
}

static void speaker_sample(int previous, u32 now)
{
    if (r_mode != GBR_MODE_VSH || g_devkit != GBK_DEVKIT_660 || !r_cfg.speaker_fallback ||
        sp_phase == SP_STOP || sp_phase == SP_QUEUE) return;
    if (sp_phase == SP_RETURN) {
        if (now-sp_last >= 1000000u) {
            speaker_snapshot();
            speaker_note(SP_CHECK, r_obs.route_busy);
            sp_last = now;
            if (!sp_closed || r_obs.selected != 0 || r_obs.route_busy != 0 ||
                !r_obs.imp_ok || !r_obs.a2dp_ok || r_obs.a2dp != GBR_A2DP_NONE ||
                r_obs.handle || r_obs.astate || r_obs.st_ok || r_obs.mute != 0 ||
                !speaker_identity() || _lw(g_asd_flag) || r_obs.usb_unsafe ||
                r_obs.btpage || r_obs.suspended || r_fsm.st != GBR_S_IDLE ||
                g_op_state != GBK_OP_IDLE || g_mute.owned) sp_phase = SP_STOP;
        }
        return;
    }
    if (sp_phase == SP_WAIT) {
        if (previous != GBR_S_MONITOR || r_fsm.st != GBR_S_IDLE || !r_off_is_auto ||
            !r_fsm.started || !gbr_mute_audio_ready(&r_obs) || r_obs.mute != 0 ||
            r_obs.astate != 1 || r_obs.handle <= 0 || g_mute.owned) return;
        sp_imp = r_imp_uid;
        sp_bs = g_asd_uid;
        sp_resume = g_resumed_at;
        sp_session = r_obs.stream_uid;
        sp_since = sp_last = now;
        speaker_note(SP_ARMED, sp_session);
        speaker_snapshot();
    }
    /* Keeper starts audio on a new connection. While waiting for a fresh
     * session this ordinary operation may span several polls. Defer until
     * its completion is consumed, then require the full readiness interval. */
    if (r_fsm.st != GBR_S_IDLE ||
        (g_op_state != GBK_OP_IDLE && !(sp_phase == SP_CHECK && g_op_act == GBK_A_ASTART)) ||
        g_mute.owned ||
        g_mute_acq || r_mute_record || r_mute_adopt || !speaker_identity() ||
        !r_obs.imp_ok || !r_obs.a2dp_ok || r_obs.bt_param != 1 || r_obs.bt_active != 1 ||
        r_obs.usb_unsafe || r_obs.btpage || r_obs.suspended || r_obs.mute != 0 ||
        now-sp_since > 180000000u || now-sp_last > 1250000u) {
        speaker_note(SP_STOP, 1);
        return;
    }
    sp_last = now;
    if (sp_phase == SP_CHECK) {
        if (g_op_state != GBK_OP_IDLE || g_as.inhibit) {
            sp_candidate = 0;
            return;
        }
        speaker_reconnect(now);
        return;
    }
    if (r_obs.a2dp != GBR_A2DP_NONE) {
        if (sp_phase == SP_LOST || r_obs.selected != 1 ||
            (r_obs.st_ok && r_obs.stream_uid != sp_session)) {
            speaker_snapshot();
            speaker_note(SP_STOP, 2);
        } else if (!sp_reported && now-sp_since >= 30000000u) {
            sp_reported = 1;
            speaker_snapshot();
            speaker_note(SP_ARMED, r_obs.a2dp);
        }
        return;
    }
    if (sp_phase == SP_ARMED) {
        sp_drop = now;
        speaker_snapshot();
        speaker_note(SP_LOST, r_obs.route_busy);
    }
    if (r_obs.selected != 1 || now-sp_drop >= 12000000u) {
        speaker_snapshot();
        speaker_note(SP_STOP, 3);
        return;
    }
    if (r_obs.route_busy || r_obs.astate || r_obs.handle || r_obs.st_ok ||
        restart_hid_busy() || g_as.pending || gbk_rec_active(&g_rec) || !speaker_retired()) {
        sp_samples = 0;
        return;
    }
    if (!sp_samples++) sp_clear = now;
    if (sp_samples < 10 || now-sp_clear < 5000000u) return;
    speaker_snapshot();
    speaker_note(SP_QUEUE, (s32)sp_samples);
    sp_queued = now;
    op_start(SPEAKER_OP, 0);
}
