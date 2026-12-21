/*
 * PS5XR - input: action sets, actions, suggested bindings and their values.
 *
 * The Sense controllers are offered to the app as the closest profile it
 * suggested bindings for, in this order: Oculus Touch and Meta's later Touch
 * controllers (same layout: stick, trigger, grip, two face buttons, menu),
 * Valve Index, Windows MR, HTC Vive, the KHR simple controller, Oculus Go,
 * then the other two-handed layouts (Pico, Vive Focus 3 and Cosmos, HP
 * Reverb, Samsung Odyssey). A game that only knows a newer headset still gets
 * input: every input id they use is one eval_source reads. Sense buttons: cross/circle are A/B on the
 * right, square/triangle X/Y on the left, options/create the menu buttons.
 */
#include "xr_buttons.h"
#include "xr_feel.h"
#include "xr_internal.h"
#include "xr_menu.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kProfiles[] = {
    "/interaction_profiles/oculus/touch_controller",
    "/interaction_profiles/meta/touch_controller_plus",
    "/interaction_profiles/meta/touch_controller_quest_2",
    "/interaction_profiles/meta/touch_controller_rift_cv1",
    "/interaction_profiles/meta/touch_controller_quest_1_rift_s",
    "/interaction_profiles/meta/touch_pro_controller",
    "/interaction_profiles/valve/index_controller",
    "/interaction_profiles/microsoft/motion_controller",
    "/interaction_profiles/htc/vive_controller",
    "/interaction_profiles/khr/simple_controller",
    "/interaction_profiles/oculus/go_controller",
    "/interaction_profiles/bytedance/pico4_controller",
    "/interaction_profiles/bytedance/pico_neo3_controller",
    "/interaction_profiles/htc/vive_focus3_controller",
    "/interaction_profiles/htc/vive_cosmos_controller",
    "/interaction_profiles/hp/mixed_reality_controller",
    "/interaction_profiles/samsung/odyssey_controller",
};
#define PROFILE_COUNT (sizeof kProfiles / sizeof *kProfiles)

/* -- action sets and actions ---------------------------------------------------- */
static ps5xr_actionset *g_sets;

static ps5xr_actionset *set_get(XrActionSet h)
{
    ps5xr_actionset *a = (ps5xr_actionset *)h;
    return a && a->magic == MAGIC_ACTIONSET ? a : NULL;
}

static ps5xr_action *action_get(XrAction h)
{
    ps5xr_action *a = (ps5xr_action *)h;
    return a && a->magic == MAGIC_ACTION ? a : NULL;
}

static XrResult XRAPI_CALL x_CreateActionSet(XrInstance instance, const XrActionSetCreateInfo *info, XrActionSet *out)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    if (!info->actionSetName[0])
        return XR_ERROR_NAME_INVALID;
    if (!info->localizedActionSetName[0])
        return XR_ERROR_LOCALIZED_NAME_INVALID;
    for (ps5xr_actionset *s = g_sets; s; s = s->next)
        if (s->inst == inst && !strcmp(s->name, info->actionSetName))
            return XR_ERROR_NAME_DUPLICATED;
    ps5xr_actionset *set = calloc(1, sizeof *set);
    if (!set)
        return XR_ERROR_OUT_OF_MEMORY;
    set->magic = MAGIC_ACTIONSET;
    set->inst = inst;
    snprintf(set->name, sizeof set->name, "%s", info->actionSetName);
    set->priority = info->priority;
    set->next = g_sets;
    g_sets = set;
    *out = (XrActionSet)set;
    return XR_SUCCESS;
}

static void set_free(ps5xr_actionset *set);

static XrResult XRAPI_CALL x_DestroyActionSet(XrActionSet h)
{
    ps5xr_actionset *set = set_get(h);
    if (!set)
        return XR_ERROR_HANDLE_INVALID;
    set_free(set);
    return XR_SUCCESS;
}

/* The instance takes its action sets with it. Left behind, they answered for the next instance when it got the same
 * address: Unity starts OpenXR anew for a scene and heard XR_ERROR_NAME_DUPLICATED, so the game had no controllers
 * from then on (DFX 583). */
void input_instance_gone(ps5xr_instance *inst)
{
    for (ps5xr_actionset *set = g_sets, *n; set; set = n) {
        n = set->next;
        if (set->inst == inst)
            set_free(set);
    }
}

static void set_free(ps5xr_actionset *set)
{
    /* An attached set an app destroys while its session lives (OpenComposite does on a second manifest) leaves the
     * session's list: sync and the bindings read it */
    ps5xr_session *sess = set->inst ? set->inst->session : NULL;
    if (sess) {
        uint32_t n = 0;
        for (uint32_t k = 0; k < sess->attached_count; k++)
            if (sess->attached_sets[k] != set)
                sess->attached_sets[n++] = sess->attached_sets[k];
        sess->attached_count = n;
    }
    for (ps5xr_actionset **p = &g_sets; *p; p = &(*p)->next)
        if (*p == set) {
            *p = set->next;
            break;
        }
    for (ps5xr_action *a = set->actions, *n; a; a = n) {
        n = a->next;
        sess_action_gone(a);
        a->magic = 0;
        free(a);
    }
    set->magic = 0;
    free(set);
}

static XrResult XRAPI_CALL x_CreateAction(XrActionSet h, const XrActionCreateInfo *info, XrAction *out)
{
    ps5xr_actionset *set = set_get(h);
    if (!set)
        return XR_ERROR_HANDLE_INVALID;
    if (set->attached)
        return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
    if (!info->actionName[0])
        return XR_ERROR_NAME_INVALID;
    if (info->countSubactionPaths > MAX_SUBACTIONS)
        return XR_ERROR_PATH_COUNT_EXCEEDED;
    for (ps5xr_action *a = set->actions; a; a = a->next)
        if (!strcmp(a->name, info->actionName))
            return XR_ERROR_NAME_DUPLICATED;
    for (uint32_t i = 0; i < info->countSubactionPaths; i++) {
        const char *p = path_str(set->inst, info->subactionPaths[i]);
        if (strcmp(p, "/user/hand/left") && strcmp(p, "/user/hand/right") && strcmp(p, "/user/head") &&
            strcmp(p, "/user/gamepad") && strncmp(p, "/user/", 6))
            return XR_ERROR_PATH_UNSUPPORTED;
    }
    ps5xr_action *a = calloc(1, sizeof *a);
    if (!a)
        return XR_ERROR_OUT_OF_MEMORY;
    a->magic = MAGIC_ACTION;
    a->set = set;
    snprintf(a->name, sizeof a->name, "%s", info->actionName);
    a->type = info->actionType;
    a->sub_count = info->countSubactionPaths;
    memcpy(a->subs, info->subactionPaths, a->sub_count * sizeof(XrPath));
    a->next = set->actions;
    set->actions = a;
    *out = (XrAction)a;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_DestroyAction(XrAction h)
{
    ps5xr_action *a = action_get(h);
    if (!a)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_actionset *set = a->set;
    for (ps5xr_action **p = &set->actions; *p; p = &(*p)->next)
        if (*p == a) {
            *p = a->next;
            break;
        }
    sess_action_gone(a);
    a->magic = 0;
    free(a);
    return XR_SUCCESS;
}

/* -- bindings --------------------------------------------------------------------- */
static int profile_index(const char *p)
{
    for (size_t i = 0; i < PROFILE_COUNT; i++)
        if (!strcmp(p, kProfiles[i]))
            return (int)i;
    return -1;
}

static XrResult XRAPI_CALL x_SuggestInteractionProfileBindings(XrInstance instance,
                                                               const XrInteractionProfileSuggestedBinding *sb)
{
    ps5xr_instance *inst = inst_get(instance);
    if (!inst)
        return XR_ERROR_HANDLE_INVALID;
    const char *profile = path_str(inst, sb->interactionProfile);
    const bool eye_gaze = !strcmp(profile, "/interaction_profiles/ext/eye_gaze_interaction");
    if (profile_index(profile) < 0 && !eye_gaze) {
        /* Mods suggest bindings for every headset they know (Pico, Cosmos,
         * HP Reverb...) and some stop at the first error, so other valid
         * profiles are accepted and ignored. */
        if (strncmp(profile, "/interaction_profiles/", 22))
            return XR_ERROR_PATH_UNSUPPORTED;
        XRLOG("input: profile %s accepted, not used", profile);
        return XR_SUCCESS;
    }
    for (uint32_t i = 0; i < sb->countSuggestedBindings; i++) {
        ps5xr_action *a = action_get(sb->suggestedBindings[i].action);
        if (!a)
            return XR_ERROR_HANDLE_INVALID;
        if (a->set->attached)
            return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
        const char *b = path_str(inst, sb->suggestedBindings[i].binding);
        if (strncmp(b, "/user/", 6))
            return XR_ERROR_PATH_UNSUPPORTED;
    }
    uint32_t slot = inst->suggested_count;
    for (uint32_t i = 0; i < inst->suggested_count; i++)
        if (inst->suggested[i].profile == sb->interactionProfile)
            slot = i;
    if (slot == MAX_PROFILES)
        return XR_ERROR_LIMIT_REACHED;
    if (slot == inst->suggested_count)
        inst->suggested_count++;
    inst->suggested[slot].profile = sb->interactionProfile;
    uint32_t n = sb->countSuggestedBindings;
    if (n > 128)
        n = 128;
    inst->suggested[slot].count = n;
    for (uint32_t i = 0; i < n; i++) {
        inst->suggested[slot].b[i].action = sb->suggestedBindings[i].action;
        inst->suggested[slot].b[i].binding = sb->suggestedBindings[i].binding;
    }
    XRLOG("input: %u bindings for %s", n, profile);
    return XR_SUCCESS;
}

/* The profile the controllers are shown as: the best one the app knows. */
static XrPath choose_profile(ps5xr_instance *inst)
{
    int best = -1;
    XrPath path = XR_NULL_PATH;
    for (uint32_t i = 0; i < inst->suggested_count; i++) {
        int k = profile_index(path_str(inst, inst->suggested[i].profile));
        if (k >= 0 && (best < 0 || k < best)) {
            best = k;
            path = inst->suggested[i].profile;
        }
    }
    return path;
}

/* Unreal's OpenXR plugin puts every action in one set ("ue4"; "ue" in UE5) and suggests, for each
 * profile, the keys the game's input settings map for that controller. A game whose Touch keys leave
 * actions out can't be played on Touch: Moss VR (report 238) logged "set 'ue4': 14 of 27 actions bound;
 * none for ui_menu, ui_click, ui_back, rightgrab, leftgrab, heroprimary ..." and its player couldn't get
 * past its play-area screen, while its Index map has 21 bindings and Vive's 20. For an Unreal set the
 * controllers are shown as the profile that binds the most of its actions (ties keep the preference
 * order, so a game whose Touch map is whole, Subside's 26 of 26, stays on Touch). Unity's one set per
 * controller and OpenComposite's legacy trackpad actions, which only Vive/Index bind by design, keep
 * the preference order: their games work on Touch as they are. */
static bool unreal_set(const char *name)
{
    return !strcmp(name, "ue4") || !strcmp(name, "ue") || !strcmp(name, "ue5");
}

static uint32_t bound_in(const ps5xr_instance *inst, uint32_t slot, const ps5xr_actionset *set)
{
    uint32_t n = 0;
    for (const ps5xr_action *a = set->actions; a; a = a->next) {
        if (a->type == XR_ACTION_TYPE_VIBRATION_OUTPUT)
            continue;
        for (uint32_t j = 0; j < inst->suggested[slot].count; j++)
            if ((const ps5xr_action *)inst->suggested[slot].b[j].action == a) {
                n++;
                break;
            }
    }
    return n;
}

XrPath input_choose_profile(ps5xr_instance *inst, ps5xr_actionset *const *sets, uint32_t count)
{
    XrPath path = choose_profile(inst);
    for (uint32_t k = 0; k < count; k++) {
        if (!unreal_set(sets[k]->name))
            continue;
        uint32_t best = 0, shown = 0;
        int best_rank = -1;
        XrPath pick = path;
        for (uint32_t i = 0; i < inst->suggested_count; i++) {
            const int rank = profile_index(path_str(inst, inst->suggested[i].profile));
            if (rank < 0)
                continue;
            const uint32_t n = bound_in(inst, i, sets[k]);
            if (inst->suggested[i].profile == path)
                shown = n;
            if (n > best || (n && n == best && rank < best_rank)) {
                best = n;
                best_rank = rank;
                pick = inst->suggested[i].profile;
            }
        }
        if (pick != path && best > shown) {
            XRLOG("input: Unreal's set '%s' binds %u actions in %s and %u in %s: shown as %s", sets[k]->name, shown,
                  path ? path_str(inst, path) : "(none)", best, path_str(inst, pick), path_str(inst, pick));
            path = pick;
        }
        break;
    }
    return path;
}

/* Quest, Rift and Pico controllers have one menu button an app can read, on the left hand. Of the PS VR2 pair the left's is
 * Create, and players press the right's Options, which carries the same three lines: it did nothing in 30 of the 40 PC and
 * Quest games of the open reports (The Thrill of the Fight 2, 616: "meta start button dont work"; held, it recentred). So
 * it presses the left's too, unless the game has a menu button of its own for the right hand. */
static bool one_menu_button(const ps5xr_session *s)
{
    bool left = false;
    for (uint32_t k = 0; k < s->attached_count; k++)
        for (const ps5xr_action *a = s->attached_sets[k]->actions; a; a = a->next)
            for (uint32_t i = 0; i < a->bind_count; i++) {
                const char *p = path_str(s->inst, a->binds[i]);
                if (!strncmp(p, "/user/hand/right/input/menu", 27))
                    return false;
                left |= !strncmp(p, "/user/hand/left/input/menu", 26);
            }
    return left;
}

void input_on_attach(ps5xr_session *s)
{
    ps5xr_instance *inst = s->inst;
    XrPath profile = input_choose_profile(inst, s->attached_sets, s->attached_count);
    s->profile[0] = s->profile[1] = profile;
    for (uint32_t k = 0; k < s->attached_count; k++)
        for (ps5xr_action *a = s->attached_sets[k]->actions; a; a = a->next) {
            a->bind_count = 0;
            for (uint32_t i = 0; i < inst->suggested_count; i++) {
                /* The chosen controller profile, and always the eye-gaze
                 * profile (its own top-level path, independent of controllers). */
                bool gaze = !strcmp(path_str(inst, inst->suggested[i].profile),
                                    "/interaction_profiles/ext/eye_gaze_interaction");
                if (inst->suggested[i].profile != profile && !gaze)
                    continue;
                for (uint32_t j = 0; j < inst->suggested[i].count && a->bind_count < MAX_BINDINGS; j++)
                    if ((ps5xr_action *)inst->suggested[i].b[j].action == a)
                        a->binds[a->bind_count++] = inst->suggested[i].b[j].binding;
            }
        }
    XRLOG("input: controllers shown as %s", profile ? path_str(inst, profile) : "(none)");
    s->options_menu = one_menu_button(s);
    if (s->options_menu)
        XRLOG("input: Options presses the game's menu button too (it has one on the left hand only)");
    /* What each set can hear in that profile: a game whose buttons do nothing (Synth Riders, report
     * 107; Google Earth's tilt and rotate, 111) shows here whether its actions got any binding. */
    for (uint32_t k = 0; k < s->attached_count; k++) {
        char unbound[160] = "";
        size_t used = 0;
        uint32_t n = 0, bound = 0;
        for (ps5xr_action *a = s->attached_sets[k]->actions; a; a = a->next) {
            if (a->type == XR_ACTION_TYPE_VIBRATION_OUTPUT)
                continue;
            n++;
            if (a->bind_count) {
                bound++;
                a->logged = 0;
            } else if (used + strlen(a->name) + 3 < sizeof unbound) {
                used += (size_t)snprintf(unbound + used, sizeof unbound - used, "%s%s", used ? ", " : "", a->name);
            }
        }
        XRLOG("input: set '%s': %u of %u actions bound%s%s", s->attached_sets[k]->name, bound, n,
              bound < n ? "; none for " : "", bound < n ? unbound : "");
    }
    /* Every action's bindings in that profile, and with "none" those it has none for (the summary above stops at
     * 160 characters): Vertigo Remastered (report 305, "square and cross not registered") listed 24 unbound of 42
     * there, and OpenComposite logs only the paths it translates, so neither said whether its reload had a button
     * on Touch. Paths short: left/ and right/ for /user/hand/<hand>/input/. */
    for (uint32_t k = 0; k < s->attached_count; k++) {
        char line[720];
        size_t used = 0;
        unsigned part = 0;
        for (ps5xr_action *a = s->attached_sets[k]->actions; a; a = a->next) {
            if (a->type == XR_ACTION_TYPE_VIBRATION_OUTPUT)
                continue;
            char item[320];
            int n = snprintf(item, sizeof item, "%s <-%s", a->name, a->bind_count ? "" : " none");
            for (uint32_t b = 0; b < a->bind_count && n > 0 && (size_t)n < sizeof item - 1; b++) {
                const char *p = path_str(inst, a->binds[b]);
                const char *hand = !strncmp(p, "/user/hand/left/input/", 22) ? "left/" : !strncmp(p, "/user/hand/right/input/", 23) ? "right/" : "";
                const char *rest = *hand ? p + (hand[0] == 'l' ? 22 : 23) : p;
                n += snprintf(item + n, sizeof item - (size_t)n, "%s %s%s", b ? "," : "", hand, rest);
            }
            size_t len = n < 0 ? 0 : (size_t)n >= sizeof item ? sizeof item - 1 : (size_t)n;
            if (used && used + 2 + len >= sizeof line) {
                XRLOG("input: set '%s' bindings %u: %s", s->attached_sets[k]->name, ++part, line);
                used = 0;
            }
            if (used) {
                memcpy(line + used, "; ", 2);
                used += 2;
            }
            if (len >= sizeof line - used)
                len = sizeof line - used - 1;
            memcpy(line + used, item, len);
            used += len;
            line[used] = 0;
        }
        if (used)
            XRLOG("input: set '%s' bindings %u: %s", s->attached_sets[k]->name, ++part, line);
    }
    XrEventDataInteractionProfileChanged e = {XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED};
    e.session = (XrSession)s;
    inst_push_event(inst, &e, sizeof e);
}

static XrResult XRAPI_CALL x_AttachSessionActionSets(XrSession session, const XrSessionActionSetsAttachInfo *info)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    /* XR_PS5XR_reattach_action_sets: a second attach replaces the sets (the earlier ones stay immutable). OpenComposite
     * otherwise restarts the whole session to load a game's inputs, and Unity games hung in that restart on the console
     * (/gvr 340 352 353 356 365 366 377 378 406: `Restarting session for inputs...` never finished). */
    const bool again = s->attached;
    if (again && !s->inst->ext.reattach_sets)
        return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
    if (info->countActionSets > 16)
        return XR_ERROR_LIMIT_REACHED;
    for (uint32_t i = 0; i < info->countActionSets; i++)
        if (!set_get(info->actionSets[i]))
            return XR_ERROR_HANDLE_INVALID;
    s->attached_count = 0;
    for (uint32_t i = 0; i < info->countActionSets; i++) {
        ps5xr_actionset *set = set_get(info->actionSets[i]);
        set->attached = true;
        s->attached_sets[s->attached_count++] = set;
    }
    s->attached = true;
    if (again)
        XRLOG("input: %u action sets attached again on the running session", s->attached_count);
    input_on_attach(s);
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetCurrentInteractionProfile(XrSession session, XrPath top, XrInteractionProfileState *st)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    if (!s->attached)
        return XR_ERROR_ACTIONSET_NOT_ATTACHED;
    const char *p = path_str(s->inst, top);
    st->interactionProfile = XR_NULL_PATH;
    if (!strcmp(p, "/user/hand/left"))
        st->interactionProfile = s->profile[0];
    else if (!strcmp(p, "/user/hand/right"))
        st->interactionProfile = s->profile[1];
    else if (!strcmp(p, "/user/eyes_ext")) {
        /* The eye-gaze profile when the app suggested bindings for it. */
        for (uint32_t i = 0; i < s->inst->suggested_count; i++)
            if (!strcmp(path_str(s->inst, s->inst->suggested[i].profile),
                        "/interaction_profiles/ext/eye_gaze_interaction"))
                st->interactionProfile = s->inst->suggested[i].profile;
    } else if (strncmp(p, "/user/", 6))
        return XR_ERROR_PATH_UNSUPPORTED;
    return XR_SUCCESS;
}

/* -- evaluating an input source ----------------------------------------------------- */
enum { SRC_NONE, SRC_BOOL, SRC_FLOAT, SRC_VEC2, SRC_POSE, SRC_HAPTIC };

typedef struct {
    int type;
    int hand;      /* 0 left, 1 right */
    bool b;
    float f;
    float v[2];
    int pose;      /* 0 grip, 1 aim */
} src_val;

/* "/user/hand/<h>/input/<id>[/<comp>]" or ".../output/haptic", or the eye-gaze
 * path "/user/eyes_ext/input/gaze_ext/pose" (hand -1). */
static bool parse_binding(const char *p, int *hand, char *id, size_t idn, char *comp, size_t compn, bool *output)
{
    const char *rest;
    if (!strncmp(p, "/user/hand/left/", 16)) {
        *hand = 0;
        rest = p + 16;
    } else if (!strncmp(p, "/user/hand/right/", 17)) {
        *hand = 1;
        rest = p + 17;
    } else if (!strncmp(p, "/user/eyes_ext/", 15)) {
        *hand = -1;
        rest = p + 15;
    } else {
        return false;
    }
    if (!strncmp(rest, "input/", 6)) {
        *output = false;
        rest += 6;
    } else if (!strncmp(rest, "output/", 7)) {
        *output = true;
        rest += 7;
    } else {
        return false;
    }
    const char *slash = strchr(rest, '/');
    size_t n = slash ? (size_t)(slash - rest) : strlen(rest);
    if (n >= idn)
        return false;
    memcpy(id, rest, n);
    id[n] = 0;
    snprintf(comp, compn, "%s", slash ? slash + 1 : "");
    return true;
}

static src_val eval_source(const ps5xr_session *s, XrPath binding)
{
    src_val v = {0};
    char id[32], comp[32];
    bool output;
    if (!parse_binding(path_str(s->inst, binding), &v.hand, id, sizeof id, comp, sizeof comp, &output))
        return v;
    if (output) {
        v.type = !strcmp(id, "haptic") ? SRC_HAPTIC : SRC_NONE;
        return v;
    }
    if (v.hand == -1) {
        /* eye gaze: /user/eyes_ext/input/gaze_ext/pose */
        if (!strcmp(id, "gaze_ext")) {
            v.type = SRC_POSE;
            v.pose = 2; /* gaze */
        }
        return v;
    }
    /* A path without a component means the identifier's default one (OpenXR
     * 1.0, 6.3.2): value for an analog trigger or grip, click for a button.
     * REFramework binds ".../input/trigger" and ".../input/squeeze" bare. */
    if (!comp[0]) {
        if (!strcmp(id, "trigger") || !strcmp(id, "squeeze"))
            snprintf(comp, sizeof comp, "value");
        else if (!strcmp(id, "a") || !strcmp(id, "b") || !strcmp(id, "x") || !strcmp(id, "y") ||
                 !strcmp(id, "menu") || !strcmp(id, "system") || !strcmp(id, "select"))
            snprintf(comp, sizeof comp, "click");
    }
    const psvr2_controller *c = &s->ctl[v.hand];
    const uint32_t b = c->buttons;
    const float mag = sqrtf(c->stick[0] * c->stick[0] + c->stick[1] * c->stick[1]);
#define BOOLV(x) do { v.type = SRC_BOOL; v.b = (x); return v; } while (0)
#define FLOATV(x) do { v.type = SRC_FLOAT; v.f = (x); return v; } while (0)
    if (!strcmp(id, "grip") || !strcmp(id, "aim") || !strcmp(id, "palm_ext") || !strcmp(id, "grip_surface")) {
        v.type = SRC_POSE;
        v.pose = !strcmp(id, "aim") ? 1 : 0;
        return v;
    }
    if (!strcmp(id, "trigger")) {
        if (!strcmp(comp, "value")) FLOATV(c->trigger);
        if (!strcmp(comp, "click")) BOOLV((b & PSVR2_BTN_TRIGGER) != 0);
        if (!strcmp(comp, "touch")) BOOLV(c->trigger > 0.02f || (c->touches & PSVR2_BTN_TRIGGER) || (b & PSVR2_BTN_TRIGGER));
    }
    if (!strcmp(id, "squeeze")) {
        if (!strcmp(comp, "value") || !strcmp(comp, "force")) FLOATV(c->grip);
        if (!strcmp(comp, "click")) BOOLV((b & PSVR2_BTN_GRIP) != 0);
        if (!strcmp(comp, "touch")) BOOLV(c->grip > 0.02f || (b & PSVR2_BTN_GRIP));
    }
    if (!strcmp(id, "thumbstick") || !strcmp(id, "trackpad") || !strcmp(id, "joystick")) {
        if (!comp[0]) {
            v.type = SRC_VEC2;
            v.v[0] = c->stick[0];
            v.v[1] = c->stick[1];
            return v;
        }
        if (!strcmp(comp, "x")) FLOATV(c->stick[0]);
        if (!strcmp(comp, "y")) FLOATV(c->stick[1]);
        if (!strcmp(comp, "click")) BOOLV((b & PSVR2_BTN_STICK) != 0);
        if (!strcmp(comp, "touch")) BOOLV(mag > 0.05f || (b & PSVR2_BTN_STICK) || (c->touches & PSVR2_BTN_STICK));
        if (!strcmp(comp, "force")) FLOATV((b & PSVR2_BTN_STICK) ? 1.0f : 0.0f);
    }
    /* Face buttons: a Touch left hand has X/Y, an Index left hand has A/B on
     * the same buttons. */
    uint32_t face = 0;
    if (!strcmp(id, "a")) face = v.hand ? PSVR2_BTN_A : PSVR2_BTN_X;
    if (!strcmp(id, "b")) face = v.hand ? PSVR2_BTN_B : PSVR2_BTN_Y;
    if (!strcmp(id, "x")) face = PSVR2_BTN_X;
    if (!strcmp(id, "y")) face = PSVR2_BTN_Y;
    if (face) {
        if (!strcmp(comp, "click")) BOOLV((b & face) != 0);
        if (!strcmp(comp, "touch")) BOOLV((b & face) != 0 || (c->touches & face));
    }
    if (!strcmp(id, "menu") || !strcmp(id, "system")) {
        const bool options = !strcmp(id, "menu") && !v.hand && s->options_menu && s->ctl[1].connected &&
                             (s->ctl[1].buttons & PSVR2_BTN_MENU);
        if (!strcmp(comp, "click")) BOOLV((b & PSVR2_BTN_MENU) != 0 || options);
    }
    if (!strcmp(id, "select") && !strcmp(comp, "click"))
        BOOLV((b & PSVR2_BTN_TRIGGER) != 0);
    if (!strcmp(id, "thumbrest") && !strcmp(comp, "touch"))
        BOOLV(false);
#undef BOOLV
#undef FLOATV
    return v;
}

static int sub_hand(const ps5xr_session *s, XrPath sub)
{
    if (!sub)
        return -1;
    const char *p = path_str(s->inst, sub);
    if (!strcmp(p, "/user/hand/left"))
        return 0;
    if (!strcmp(p, "/user/hand/right"))
        return 1;
    return -2; /* a top-level path with no controller behind it */
}

/* Which hand and which pose an action's binding gives for a subaction path. */
bool input_pose_binding(ps5xr_session *s, ps5xr_action *a, XrPath sub, int *hand, int *kind)
{
    const int want = sub_hand(s, sub);
    if (want == -2)
        return false;
    for (uint32_t i = 0; i < a->bind_count; i++) {
        src_val v = eval_source(s, a->binds[i]);
        if (v.type != SRC_POSE || (want >= 0 && v.hand != want))
            continue;
        *hand = v.hand;
        *kind = v.pose;
        return true;
    }
    return false;
}

/* -- syncing ---------------------------------------------------------------------- */
void input_sync_controllers(ps5xr_session *s, XrTime time)
{
    psvr2_poll();
    uint64_t us = xr_to_us(time);
    for (int side = 0; side < 2; side++)
        psvr2_get_controller(side, us, &s->ctl[side]);
    buttons_read();
    menu_controllers(s->ctl); /* the menu in the headset sees them first (xr_menu.c) */
    s->ctl_time = time;
}

static void update_state(ps5xr_session *s, ps5xr_action *a, int slot, int hand, XrTime now)
{
    bool active = false, bval = false;
    float fval = 0, v2[2] = {0, 0};
    const bool prevb = a->st[slot].bval;
    XrPath hit = XR_NULL_PATH; /* the binding the value came from */
    for (uint32_t i = 0; i < a->bind_count; i++) {
        src_val v = eval_source(s, a->binds[i]);
        const bool b0 = bval;
        const float f0 = fabsf(fval), m0 = v2[0] * v2[0] + v2[1] * v2[1];
        if (v.type == SRC_NONE || v.type == SRC_HAPTIC || v.type == SRC_POSE)
            continue;
        if (hand >= 0 && v.hand != hand)
            continue;
        if (!s->ctl[v.hand].connected)
            continue;
        active = true;
        switch (a->type) {
        case XR_ACTION_TYPE_BOOLEAN_INPUT:
            if (v.type == SRC_BOOL)
                bval |= v.b;
            else if (v.type == SRC_FLOAT)
                bval |= prevb ? v.f > 0.40f : v.f > 0.55f;
            else if (v.type == SRC_VEC2)
                bval |= sqrtf(v.v[0] * v.v[0] + v.v[1] * v.v[1]) > 0.5f;
            break;
        case XR_ACTION_TYPE_FLOAT_INPUT: {
            float f = v.type == SRC_BOOL ? (v.b ? 1.0f : 0.0f) : v.type == SRC_FLOAT ? v.f : v.v[0];
            if (fabsf(f) > fabsf(fval))
                fval = f;
            break;
        }
        case XR_ACTION_TYPE_VECTOR2F_INPUT: {
            float x = v.type == SRC_VEC2 ? v.v[0] : v.type == SRC_FLOAT ? v.f : (v.b ? 1.0f : 0.0f);
            float y = v.type == SRC_VEC2 ? v.v[1] : 0.0f;
            if (x * x + y * y > v2[0] * v2[0] + v2[1] * v2[1]) {
                v2[0] = x;
                v2[1] = y;
            }
            break;
        }
        default:
            break;
        }
        if (bval != b0 || fabsf(fval) > f0 || v2[0] * v2[0] + v2[1] * v2[1] > m0)
            hit = a->binds[i];
    }
    if (a->type == XR_ACTION_TYPE_POSE_INPUT) {
        int h, k;
        XrPath sub = hand == 0 || hand == 1 ? path_get(s->inst, hand ? "/user/hand/right" : "/user/hand/left")
                                            : XR_NULL_PATH;
        active = hand <= 1 && input_pose_binding(s, a, sub, &h, &k) && s->ctl[h].connected;
    }
    typeof(a->st[0]) *st = &a->st[slot];
    const bool was_active = st->active;
    st->active = active && s->state == XR_SESSION_STATE_FOCUSED;
    st->bchanged = st->active && was_active && bval != st->bval;
    st->fchanged = st->active && was_active && fval != st->fval;
    st->v2changed = st->active && was_active && (v2[0] != st->v2[0] || v2[1] != st->v2[1]);
    if (st->bchanged || st->fchanged || st->v2changed)
        st->changed_at = now;
    /* The first presses of each action, with the binding behind them: whether a press reaches the game
     * at all, and as which action (a trigger counted twice, a button that does nothing). */
    static uint32_t lines;
    if (st->active && was_active && a->logged < 4 && lines < 400) {
        const bool b = a->type == XR_ACTION_TYPE_BOOLEAN_INPUT && bval != st->bval;
        const bool f = a->type == XR_ACTION_TYPE_FLOAT_INPUT && (fabsf(fval) > 0.5f) != (fabsf(st->fval) > 0.5f);
        const float m = v2[0] * v2[0] + v2[1] * v2[1], m1 = st->v2[0] * st->v2[0] + st->v2[1] * st->v2[1];
        const bool v = a->type == XR_ACTION_TYPE_VECTOR2F_INPUT && (m > 0.25f) != (m1 > 0.25f);
        if (b || f || v) {
            a->logged++, lines++;
            char val[40];
            if (b)
                snprintf(val, sizeof val, "%s", bval ? "pressed" : "released");
            else if (f)
                snprintf(val, sizeof val, "%.2f", (double)fval);
            else
                snprintf(val, sizeof val, "%.2f,%.2f", (double)v2[0], (double)v2[1]);
            XRLOG("input: %s/%s%s -> %s from %s", a->set->name, a->name,
                  slot < MAX_SUBACTIONS ? (hand == 0 ? " left" : hand == 1 ? " right" : "") : "", val,
                  hit ? path_str(s->inst, hit) : "-");
        }
    }
    st->bval = st->active ? bval : false;
    st->fval = st->active ? fval : 0.0f;
    st->v2[0] = st->active ? v2[0] : 0.0f;
    st->v2[1] = st->active ? v2[1] : 0.0f;
}

static XrResult XRAPI_CALL u_SyncActions(XrSession session, const XrActionsSyncInfo *info)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    for (uint32_t i = 0; i < info->countActiveActionSets; i++) {
        ps5xr_actionset *set = set_get(info->activeActionSets[i].actionSet);
        if (!set)
            return XR_ERROR_HANDLE_INVALID;
        if (!set->attached)
            return XR_ERROR_ACTIONSET_NOT_ATTACHED;
    }
    /* Which sets the game syncs, when that changes (the first 16 times): a set the game never activates hears no
     * press however it is bound (report 305's open question). */
    static uintptr_t last_sets;
    static unsigned set_changes;
    uintptr_t sig = info->countActiveActionSets;
    for (uint32_t i = 0; i < info->countActiveActionSets; i++)
        sig = sig * 31u + (uintptr_t)info->activeActionSets[i].actionSet + (uintptr_t)info->activeActionSets[i].subactionPath;
    if (sig != last_sets && set_changes < 16) {
        char names[600];
        size_t used = 0;
        names[0] = 0;
        for (uint32_t i = 0; i < info->countActiveActionSets && used < sizeof names - 1; i++) {
            const ps5xr_actionset *set = set_get(info->activeActionSets[i].actionSet);
            const char *sub = info->activeActionSets[i].subactionPath ? path_str(s->inst, info->activeActionSets[i].subactionPath) : "";
            int n = snprintf(names + used, sizeof names - used, "%s%s%s%s", used ? ", " : "", set->name, *sub ? " " : "", sub);
            used = n < 0 ? used : used + (size_t)n >= sizeof names ? sizeof names - 1 : used + (size_t)n;
        }
        XRLOG("input: game syncs %u set(s): %s", info->countActiveActionSets, names);
        last_sets = sig;
        set_changes++;
    }
    /* Adaptive triggers: a hand whose weapon action set is active gets a gun's
     * trigger. Half-Life: Alyx (through OpenComposite) activates its weapon set
     * only for the hand that holds a gun. Off unless ps5xr.ini says weapon_triggers = on. */
    static int weapon_triggers = -1;
    if (weapon_triggers < 0) {
        const char *t = cfg_str("weapon_triggers", "off");
        weapon_triggers = strcmp(t, "off") && strcmp(t, "0");
    }
    if (weapon_triggers) {
        int weapon = 0;
        for (uint32_t i = 0; i < info->countActiveActionSets; i++) {
            ps5xr_actionset *set = set_get(info->activeActionSets[i].actionSet);
            if (!strstr(set->name, "weapon"))
                continue;
            const int hand = sub_hand(s, info->activeActionSets[i].subactionPath);
            weapon |= hand < 0 ? 3 : 1 << buttons_side(hand);
        }
        feel_own_triggers();
        psvr2_set_weapon_triggers(weapon);
    }
    const XrTime now = xr_now();
    input_sync_controllers(s, s->frame_display ? s->frame_display : now);
    sess_trigger_told(s, s->frame_display ? s->frame_display : now);
    for (uint32_t i = 0; i < info->countActiveActionSets; i++) {
        ps5xr_actionset *set = set_get(info->activeActionSets[i].actionSet);
        for (ps5xr_action *a = set->actions; a; a = a->next) {
            for (uint32_t k = 0; k < a->sub_count; k++)
                update_state(s, a, (int)k, sub_hand(s, a->subs[k]) >= 0 ? sub_hand(s, a->subs[k]) : 9, now);
            update_state(s, a, MAX_SUBACTIONS, -1, now);
        }
    }
    return s->state == XR_SESSION_STATE_FOCUSED ? XR_SUCCESS : XR_SESSION_NOT_FOCUSED;
}

static XrResult state_slot(ps5xr_session *s, const XrActionStateGetInfo *info, XrActionType type, ps5xr_action **out,
                           int *slot)
{
    (void)s;
    ps5xr_action *a = action_get(info->action);
    if (!a)
        return XR_ERROR_HANDLE_INVALID;
    if (!a->set->attached)
        return XR_ERROR_ACTIONSET_NOT_ATTACHED;
    if (a->type != type)
        return XR_ERROR_ACTION_TYPE_MISMATCH;
    *out = a;
    if (!info->subactionPath) {
        *slot = MAX_SUBACTIONS;
        return XR_SUCCESS;
    }
    for (uint32_t i = 0; i < a->sub_count; i++)
        if (a->subs[i] == info->subactionPath) {
            *slot = (int)i;
            return XR_SUCCESS;
        }
    return XR_ERROR_PATH_UNSUPPORTED;
}

static XrResult XRAPI_CALL u_GetActionStateBoolean(XrSession session, const XrActionStateGetInfo *info,
                                                   XrActionStateBoolean *st)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a;
    int slot;
    XrResult r = state_slot(s, info, XR_ACTION_TYPE_BOOLEAN_INPUT, &a, &slot);
    if (XR_FAILED(r))
        return r;
    st->currentState = a->st[slot].bval;
    st->changedSinceLastSync = a->st[slot].bchanged;
    st->lastChangeTime = a->st[slot].changed_at;
    st->isActive = a->st[slot].active;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL u_GetActionStateFloat(XrSession session, const XrActionStateGetInfo *info,
                                                 XrActionStateFloat *st)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a;
    int slot;
    XrResult r = state_slot(s, info, XR_ACTION_TYPE_FLOAT_INPUT, &a, &slot);
    if (XR_FAILED(r))
        return r;
    st->currentState = a->st[slot].fval;
    st->changedSinceLastSync = a->st[slot].fchanged;
    st->lastChangeTime = a->st[slot].changed_at;
    st->isActive = a->st[slot].active;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL u_GetActionStateVector2f(XrSession session, const XrActionStateGetInfo *info,
                                                    XrActionStateVector2f *st)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a;
    int slot;
    XrResult r = state_slot(s, info, XR_ACTION_TYPE_VECTOR2F_INPUT, &a, &slot);
    if (XR_FAILED(r))
        return r;
    st->currentState.x = a->st[slot].v2[0];
    st->currentState.y = a->st[slot].v2[1];
    st->changedSinceLastSync = a->st[slot].v2changed;
    st->lastChangeTime = a->st[slot].changed_at;
    st->isActive = a->st[slot].active;
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL u_GetActionStatePose(XrSession session, const XrActionStateGetInfo *info,
                                                XrActionStatePose *st)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a;
    int slot;
    XrResult r = state_slot(s, info, XR_ACTION_TYPE_POSE_INPUT, &a, &slot);
    if (XR_FAILED(r))
        return r;
    st->isActive = a->st[slot].active;
    return XR_SUCCESS;
}

/* -- bound sources and their names ---------------------------------------------------- */
static XrResult XRAPI_CALL x_EnumerateBoundSourcesForAction(XrSession session,
                                                            const XrBoundSourcesForActionEnumerateInfo *info,
                                                            uint32_t cap, uint32_t *count, XrPath *sources)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a = action_get(info->action);
    if (!a)
        return XR_ERROR_HANDLE_INVALID;
    if (!a->set->attached)
        return XR_ERROR_ACTIONSET_NOT_ATTACHED;
    *count = a->bind_count;
    if (!cap)
        return XR_SUCCESS;
    if (cap < a->bind_count)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(sources, a->binds, a->bind_count * sizeof(XrPath));
    return XR_SUCCESS;
}

static XrResult XRAPI_CALL x_GetInputSourceLocalizedName(XrSession session, const XrInputSourceLocalizedNameGetInfo *info,
                                                         uint32_t cap, uint32_t *count, char *buffer)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    char name[128] = "";
    int hand = 0;
    char id[32] = "", comp[32] = "";
    bool output;
    parse_binding(path_str(s->inst, info->sourcePath), &hand, id, sizeof id, comp, sizeof comp, &output);
    if (info->whichComponents & XR_INPUT_SOURCE_LOCALIZED_NAME_USER_PATH_BIT)
        strcat(name, hand ? "Right " : "Left ");
    if (info->whichComponents & XR_INPUT_SOURCE_LOCALIZED_NAME_INTERACTION_PROFILE_BIT)
        strcat(name, "PS VR2 Sense Controller ");
    if (info->whichComponents & XR_INPUT_SOURCE_LOCALIZED_NAME_COMPONENT_BIT) {
        const char *label = id;
        if (!strcmp(id, "a")) label = hand ? "Cross" : "Square";
        else if (!strcmp(id, "b")) label = hand ? "Circle" : "Triangle";
        else if (!strcmp(id, "x")) label = "Square";
        else if (!strcmp(id, "y")) label = "Triangle";
        else if (!strcmp(id, "trigger")) label = hand ? "R2" : "L2";
        else if (!strcmp(id, "squeeze")) label = hand ? "R1" : "L1";
        else if (!strcmp(id, "menu") || !strcmp(id, "system")) label = hand ? "Options" : "Create";
        else if (!strcmp(id, "thumbstick")) label = hand ? "Right Stick" : "Left Stick";
        strncat(name, label, sizeof name - strlen(name) - 1);
    }
    size_t n = strlen(name);
    while (n && name[n - 1] == ' ')
        name[--n] = 0;
    *count = (uint32_t)n + 1;
    if (!cap)
        return XR_SUCCESS;
    if (cap < n + 1)
        return XR_ERROR_SIZE_INSUFFICIENT;
    memcpy(buffer, name, n + 1);
    return XR_SUCCESS;
}

/* -- haptics ------------------------------------------------------------------------- */
static XrResult haptic(XrSession session, const XrHapticActionInfo *info, float amp, float secs)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a = action_get(info->action);
    if (!a)
        return XR_ERROR_HANDLE_INVALID;
    if (a->type != XR_ACTION_TYPE_VIBRATION_OUTPUT)
        return XR_ERROR_ACTION_TYPE_MISMATCH;
    if (!a->set->attached)
        return XR_ERROR_ACTIONSET_NOT_ATTACHED;
    const int want = sub_hand(s, info->subactionPath);
    bool done[2] = {false, false};
    for (uint32_t i = 0; i < a->bind_count; i++) {
        src_val v = eval_source(s, a->binds[i]);
        if (v.type != SRC_HAPTIC || (want >= 0 && v.hand != want) || done[v.hand])
            continue;
        feel_hand(buttons_side(v.hand), amp, secs); /* the hand that holds it */
        done[v.hand] = true;
    }
    return s->state == XR_SESSION_STATE_FOCUSED ? XR_SUCCESS : XR_SESSION_NOT_FOCUSED;
}

/* A negative frequency asks for a Sense adaptive trigger instead of a
 * vibration (PS5XR's own convention: OpenXR has no trigger effects).
 * -frequency is 1MABCD in decimal: M libScePad's effect mode (0 off,
 * 1 feedback, 2 weapon, ...), A-D its first four bytes; 100000 is off.
 * ps5xr.ini trigger_effects = off leaves the triggers alone. */
static bool is_trigger(float frequency)
{
    return frequency <= -100000.0f && frequency > -200000.0f;
}

static XrResult trigger(XrSession session, const XrHapticActionInfo *info, float frequency)
{
    ps5xr_session *s = sess_get(session);
    if (!s)
        return XR_ERROR_HANDLE_INVALID;
    ps5xr_action *a = action_get(info->action);
    if (!a)
        return XR_ERROR_HANDLE_INVALID;
    if (a->type != XR_ACTION_TYPE_VIBRATION_OUTPUT)
        return XR_ERROR_ACTION_TYPE_MISMATCH;
    const long code = (long)(-frequency + 0.5f);
    static int enabled = -1;
    if (enabled < 0) {
        const char *t = cfg_str("trigger_effects", "on");
        enabled = strcmp(t, "off") && strcmp(t, "0");
        XRLOG("input: Sense trigger effects %s", enabled ? "on" : "off (ps5xr.ini)");
    }
    if (!enabled)
        return XR_SUCCESS;
    const uint8_t data[4] = {(uint8_t)(code / 1000 % 10), (uint8_t)(code / 100 % 10), (uint8_t)(code / 10 % 10),
                             (uint8_t)(code % 10)};
    const int want = sub_hand(s, info->subactionPath);
    if (code / 10000 % 10)
        feel_own_triggers();
    for (int side = 0; side < 2; side++)
        if (want == -1 || want == side)
            psvr2_set_trigger(buttons_side(side), (uint32_t)(code / 10000 % 10), data);
    return s->state == XR_SESSION_STATE_FOCUSED ? XR_SUCCESS : XR_SESSION_NOT_FOCUSED;
}

static XrResult XRAPI_CALL x_ApplyHapticFeedback(XrSession session, const XrHapticActionInfo *info,
                                                 const XrHapticBaseHeader *h)
{
    if (!h || h->type != XR_TYPE_HAPTIC_VIBRATION)
        return XR_ERROR_VALIDATION_FAILURE;
    const XrHapticVibration *v = (const XrHapticVibration *)h;
    /* Any other frequency below 0 is a game's own odd number, and only the length and strength are used here: refusing it
     * lost the vibration, and ended a game that takes every error for the end (Fruit Ninja VR 2 through SteamVR, 655). */
    if (is_trigger(v->frequency))
        return trigger(session, info, v->frequency);
    float secs = v->duration <= 0 ? 0.02f : v->duration / 1e9f;
    if (secs > 3.0f)
        secs = 3.0f;
    return haptic(session, info, v->amplitude, secs);
}

static XrResult XRAPI_CALL x_StopHapticFeedback(XrSession session, const XrHapticActionInfo *info)
{
    return haptic(session, info, 0.0f, 0.0f);
}

/* -- exports --------------------------------------------------------------------------- */
/* UEVR and REFramework read actions from more than one thread (the game
 * thread and their render thread), so action state is read and written under
 * one lock. */
static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCKED(name, params, args)                       \
    static XrResult XRAPI_CALL x_##name params           \
    {                                                    \
        pthread_mutex_lock(&input_lock);                 \
        XrResult r = u_##name args;                      \
        pthread_mutex_unlock(&input_lock);               \
        return r;                                        \
    }
LOCKED(SyncActions, (XrSession session, const XrActionsSyncInfo *info), (session, info))
LOCKED(GetActionStateBoolean, (XrSession session, const XrActionStateGetInfo *info, XrActionStateBoolean *state),
       (session, info, state))
LOCKED(GetActionStateFloat, (XrSession session, const XrActionStateGetInfo *info, XrActionStateFloat *state),
       (session, info, state))
LOCKED(GetActionStateVector2f, (XrSession session, const XrActionStateGetInfo *info, XrActionStateVector2f *state),
       (session, info, state))
LOCKED(GetActionStatePose, (XrSession session, const XrActionStateGetInfo *info, XrActionStatePose *state),
       (session, info, state))

PFN_xrCreateActionSet ps5xr_xrCreateActionSet = x_CreateActionSet;
PFN_xrDestroyActionSet ps5xr_xrDestroyActionSet = x_DestroyActionSet;
PFN_xrCreateAction ps5xr_xrCreateAction = x_CreateAction;
PFN_xrDestroyAction ps5xr_xrDestroyAction = x_DestroyAction;
PFN_xrSuggestInteractionProfileBindings ps5xr_xrSuggestInteractionProfileBindings = x_SuggestInteractionProfileBindings;
PFN_xrAttachSessionActionSets ps5xr_xrAttachSessionActionSets = x_AttachSessionActionSets;
PFN_xrGetCurrentInteractionProfile ps5xr_xrGetCurrentInteractionProfile = x_GetCurrentInteractionProfile;
PFN_xrGetActionStateBoolean ps5xr_xrGetActionStateBoolean = x_GetActionStateBoolean;
PFN_xrGetActionStateFloat ps5xr_xrGetActionStateFloat = x_GetActionStateFloat;
PFN_xrGetActionStateVector2f ps5xr_xrGetActionStateVector2f = x_GetActionStateVector2f;
PFN_xrGetActionStatePose ps5xr_xrGetActionStatePose = x_GetActionStatePose;
PFN_xrSyncActions ps5xr_xrSyncActions = x_SyncActions;
PFN_xrEnumerateBoundSourcesForAction ps5xr_xrEnumerateBoundSourcesForAction = x_EnumerateBoundSourcesForAction;
PFN_xrGetInputSourceLocalizedName ps5xr_xrGetInputSourceLocalizedName = x_GetInputSourceLocalizedName;
PFN_xrApplyHapticFeedback ps5xr_xrApplyHapticFeedback = x_ApplyHapticFeedback;
PFN_xrStopHapticFeedback ps5xr_xrStopHapticFeedback = x_StopHapticFeedback;
