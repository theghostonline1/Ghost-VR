/*
 * PS5XR - an OpenXR 1.0 runtime for PlayStation VR2 on the PS5.
 *
 * Linked into the title in place of the OpenXR loader: it exports the loader's
 * entry points (xrGetInstanceProcAddr, xrCreateInstance, ...) and answers every
 * other function through xrGetInstanceProcAddr. Graphics: Vulkan
 * (XR_KHR_vulkan_enable2 / XR_KHR_vulkan_enable). Output: Hmd2's reprojection
 * on the headset (psvr2.c).
 */
#pragma once

#define XR_USE_GRAPHICS_API_VULKAN
#define XR_USE_TIMESPEC
#include <time.h>
#include <vulkan/vulkan.h>
#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "eye_turns.h"
#include "gaze.h"
#include "upscale.h"
#include "quads.h"
#include "psvr2.h"
#include "warp.h"
#include "xr_log.h"

#define PS5XR_RUNTIME_NAME "PS5XR (PlayStation VR2)"
#define PS5XR_RUNTIME_VERSION XR_MAKE_VERSION(0, 1, 0)

enum {
    MAGIC_INSTANCE = 0x58494e53,
    MAGIC_SESSION = 0x58534553,
    MAGIC_SPACE = 0x58535043,
    MAGIC_SWAPCHAIN = 0x58535743,
    MAGIC_ACTIONSET = 0x58415354,
    MAGIC_ACTION = 0x58414354,
    MAGIC_HANDTRACKER = 0x5848544b,
    MAGIC_MESSENGER = 0x58444247,
};

#define PS5XR_SYSTEM_ID ((XrSystemId)0x5052)

/* Hosted mode (ps5xr_host.h): the Vulkan entry point the app's handles
 * belong to, when no RADV archive is linked into the title. */
extern PFN_vkGetInstanceProcAddr g_host_vk_gipa;
/* the host asked for the headset to go down with the instance */
bool host_shutdown_on_destroy(void);
/* The host hands its video output to the Vulkan driver (ps5xr_host_config.release_display):
 * 0 done or nothing to do, <0 the host kept it. */
int host_release_display(void);
#define MAX_PATHS 4096
#define MAX_EVENTS 64
/* Unity's Vive tracker profile names 13 to 17 roles on one action. Refused at 8, Unity attached no input at all and the
 * game had no controllers (VR HOT 592, 609). */
#define MAX_SUBACTIONS 32
#define MAX_BINDINGS 32
#define MAX_PROFILES 24   /* suggested profiles kept; one each of kProfiles (xr_input.c) fits */
#define MAX_SWAPCHAIN_IMAGES 3
#define PS5XR_MAX_SWAPCHAIN_SIZE 8192   /* per side; the GPU takes 2D images up to 16384 */
/* What xrCreateSwapchain takes: the GPU's 2D image limit. 8192 above is only what apps are told; OpenComposite makes
 * the swapchain at the game's own texture size, both eyes side by side (Batman: Arkham VR 423: 8258x4129). */
#define PS5XR_MAX_IMAGE_SIZE 16384
#define OUT_BUFFERS 3
#define OUT_MAX 10                /* with made pictures (xr_frames.h); ps5xr_session.out_count says how many there are */
#define MAX_LAYERS 16            /* XrSystemGraphicsProperties.maxLayerCount */
#define MAX_LAYER_PASSES (2 * (MAX_LAYERS + 3)) /* layer pass dispatches a frame: one per layer and eye, the sharp parts' of quad views, the blinders' and the menu's */
#define TS_SLOTS 4               /* frames of GPU timestamps in flight */
#define LOOKS 5                  /* layer.comp's LOOK values: plain, then the picture settings with each upscaler */

/* -- math -------------------------------------------------------------------- */
typedef struct { float q[4]; float p[3]; } xpose; /* q = x,y,z,w */

xpose xp_identity(void);
xpose xp_mul(xpose a, xpose b);        /* a then b in a's frame: a * b */
xpose xp_inv(xpose a);
xpose xp_from_xr(const XrPosef *p);
void xp_to_xr(xpose a, XrPosef *out);
void xq_mul(const float a[4], const float b[4], float o[4]);
void xq_rot(const float q[4], const float v[3], float o[3]);
void xq_norm(float q[4]);
xpose xp_yaw_only(xpose a);

#define CADENCE_FRAMES 128 /* a second or three of a game's frames */

/* -- objects ----------------------------------------------------------------- */
struct ps5xr_session;

/* PS5XR's own: a second xrAttachSessionActionSets on a session replaces the attached sets (OpenXR allows one).
 * OpenComposite loads a game's inputs onto the running session with it instead of restarting the session
 * (pc/opencomposite/patches/0006). */
#define XR_PS5XR_REATTACH_ACTION_SETS_EXTENSION_NAME "XR_PS5XR_reattach_action_sets"

typedef struct ps5xr_instance {
    uint32_t magic;
    char app_name[XR_MAX_APPLICATION_NAME_SIZE];
    char engine_name[XR_MAX_ENGINE_NAME_SIZE];
    struct {
        bool vulkan2, vulkan1, timespec, local_floor, refresh_rate, debug_utils, eye_gaze,
            hand_tracking, depth_layer, visibility_mask, reattach_sets, quad_views, quad_gaze;
    } ext;
    int quads, quad_detail;      /* quad views on offer to this game (quads.h QUADS_*; fixed at its start) */
    float view_width;            /* the share of the headset's width the game draws (view_width, 1 = all of it) */
    /* paths */
    char *paths[MAX_PATHS];
    uint32_t path_count;
    pthread_mutex_t lock;
    /* events */
    XrEventDataBuffer events[MAX_EVENTS];
    uint32_t event_head, event_count;
    /* suggested bindings: profile path -> (action, binding path) list */
    struct {
        XrPath profile;
        uint32_t count;
        struct { XrAction action; XrPath binding; } b[128];
    } suggested[MAX_PROFILES];
    uint32_t suggested_count;
    struct ps5xr_session *session;
    PFN_vkGetInstanceProcAddr vk_gipa;
    VkInstance vk_inst;          /* the instance xrCreateVulkanInstanceKHR made (or the app named) */
    /* debug utils */
    struct {
        PFN_xrDebugUtilsMessengerCallbackEXT cb;
        void *user;
        XrDebugUtilsMessageSeverityFlagsEXT sev;
    } messenger;
} ps5xr_instance;

typedef struct ps5xr_actionset ps5xr_actionset;

typedef struct ps5xr_action {
    uint32_t magic;
    ps5xr_actionset *set;
    char name[XR_MAX_ACTION_NAME_SIZE];
    XrActionType type;
    uint32_t sub_count;
    XrPath subs[MAX_SUBACTIONS];
    /* resolved at attach / profile change: bindings in the current profile */
    uint32_t bind_count;
    XrPath binds[MAX_BINDINGS];
    uint32_t logged; /* input-change lines written for it (report logs) */
    /* state per subaction path index (sub_count, or 1 when none), plus [MAX_SUBACTIONS] = any */
    struct {
        bool active;
        bool bval, bprev, bchanged;
        float fval, fprev;
        bool fchanged;
        float v2[2], v2prev[2];
        bool v2changed;
        XrTime changed_at;
    } st[MAX_SUBACTIONS + 1];
    struct ps5xr_action *next;
} ps5xr_action;

struct ps5xr_actionset {
    uint32_t magic;
    ps5xr_instance *inst;
    char name[XR_MAX_ACTION_SET_NAME_SIZE];
    uint32_t priority;
    bool attached;
    ps5xr_action *actions;
    struct ps5xr_actionset *next;
};

typedef struct ps5xr_swapchain {
    uint32_t magic;
    struct ps5xr_session *session;
    VkFormat format;
    uint32_t width, height, layers, faces, mips, samples;
    XrSwapchainUsageFlags usage;
    bool is_static;
    uint32_t count;
    VkImage images[MAX_SWAPCHAIN_IMAGES];
    VkDeviceMemory memory[MAX_SWAPCHAIN_IMAGES];
    VkImageView views[MAX_SWAPCHAIN_IMAGES]; /* for the layer pass, made when first sampled */
    /* acquire order (FIFO) */
    uint32_t next_acquire;
    uint32_t acquired[MAX_SWAPCHAIN_IMAGES];
    uint32_t acquired_count;
    int32_t waited;          /* index waited and not released, -1 none */
    int32_t last_released;   /* index of the newest released image */
    uint32_t releases;       /* so many so far, the last one then (eye_turns.h) */
    uint64_t released_us;
    bool released_once;
    struct ps5xr_swapchain *next;
} ps5xr_swapchain;

enum { SPACE_REFERENCE, SPACE_ACTION };

typedef struct ps5xr_space {
    uint32_t magic;
    struct ps5xr_session *session;
    int kind;
    XrReferenceSpaceType ref;
    ps5xr_action *action;
    XrPath subaction;
    xpose offset;
    struct ps5xr_space *next;
} ps5xr_space;

typedef struct {
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr;
    PFN_vkCreateImage CreateImage;
    PFN_vkDestroyImage DestroyImage;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkBindImageMemory BindImageMemory;
    PFN_vkCreateBuffer CreateBuffer;
    PFN_vkDestroyBuffer DestroyBuffer;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkMapMemory MapMemory;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkResetCommandBuffer ResetCommandBuffer;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyImageToBuffer CmdCopyImageToBuffer;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage;
    PFN_vkCmdBlitImage CmdBlitImage;
    PFN_vkCmdClearColorImage CmdClearColorImage;
    PFN_vkCmdFillBuffer CmdFillBuffer;
    PFN_vkCreateFence CreateFence;
    PFN_vkDestroyFence DestroyFence;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkResetFences ResetFences;
    PFN_vkGetFenceStatus GetFenceStatus;
    PFN_vkQueueSubmit QueueSubmit;
    PFN_vkGetDeviceQueue GetDeviceQueue;
    PFN_vkDeviceWaitIdle DeviceWaitIdle;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceFormatProperties GetPhysicalDeviceFormatProperties;
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties;
    /* the layer pass */
    PFN_vkCreateImageView CreateImageView;
    PFN_vkDestroyImageView DestroyImageView;
    PFN_vkCreateSampler CreateSampler;
    PFN_vkDestroySampler DestroySampler;
    PFN_vkCreateShaderModule CreateShaderModule;
    PFN_vkDestroyShaderModule DestroyShaderModule;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout;
    PFN_vkCreatePipelineLayout CreatePipelineLayout;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
    PFN_vkCreateComputePipelines CreateComputePipelines;
    PFN_vkDestroyPipeline DestroyPipeline;
    PFN_vkCreateDescriptorPool CreateDescriptorPool;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    PFN_vkCmdBindPipeline CmdBindPipeline;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets;
    PFN_vkCmdPushConstants CmdPushConstants;
    PFN_vkCmdDispatch CmdDispatch;
    /* frame timing */
    PFN_vkGetPhysicalDeviceQueueFamilyProperties GetPhysicalDeviceQueueFamilyProperties;
    PFN_vkCreateQueryPool CreateQueryPool;
    PFN_vkDestroyQueryPool DestroyQueryPool;
    PFN_vkCmdResetQueryPool CmdResetQueryPool;
    PFN_vkCmdWriteTimestamp CmdWriteTimestamp;
    PFN_vkGetQueryPoolResults GetQueryPoolResults;
} vkfns;

/* A tracker sample for one display time, shared by every query in a frame. */
typedef struct {
    XrTime time;
    int tracked;
    psvr2_pose device, eyes[2];
    float lin_vel[3], ang_vel[3];
    float gaze[2];               /* quad views: where their sharp part is (quads.h), one place a display time */
    float shift[2];              /* tangents: how far right and up the picture is to be drawn, less than a pixel (xr_qssr.c) */
} head_sample;

typedef struct made_state made_state; /* xr_made.c */
typedef struct qsr_state qsr_state;   /* xr_qssr.c */

typedef struct ps5xr_session {
    uint32_t magic;
    ps5xr_instance *inst;
    XrSessionState state;
    bool running;              /* between xrBeginSession and xrEndSession */
    bool exit_requested;
    bool lost;
    /* vulkan */
    VkInstance vk_instance;
    VkPhysicalDevice vk_phys;
    VkDevice vk_device;
    uint32_t queue_family, queue_index;
    VkQueue queue;
    vkfns vk;
    VkPhysicalDeviceMemoryProperties memprops;
    /* output */
    uint32_t eye_w, eye_h;
    warp_axis warp[2][2];        /* output warp per eye, across and down (warp.h); strength 0 = off */
    int grid_deg;                /* debug: angle lines every grid_deg degrees (ps5xr.ini grid), -1 = test pattern */
    float out_scale;             /* the output eye's scale this session (output_scale_for) */
    struct { double app_ms, comp_ms, frame_ms; uint64_t n, t0, last; } out_cost; /* this launch, for render_learn_speed */
    struct { double app_ms, comp_ms, frame_ms; uint64_t n; float least; } out_part; /* its last part, for output_learn */
    uint32_t tm_reports; /* frame timing lines so far (the memory line goes with every 12th) */
    bool out_started;
    bool quad;                 /* begun with quad views: two wide pictures, then two sharp ones */
    uint32_t app_w, app_h;     /* what the game drew for an eye last, for the performance view (xr_perf.c) */
    int out_count;
    VkBuffer out_buf[OUT_MAX];
    VkDeviceMemory out_mem[OUT_MAX];
    void *out_ptr[OUT_MAX];
    int in_flight;             /* turbo: the buffer the GPU may still be at, -1 none, and its timestamps' slot */
    uint32_t in_flight_slot;
    bool in_flight_timed;
    xpose out_eye[2];          /* the eyes the last composed picture was drawn for, tracker space */
    eye_turns turns;           /* a game that draws one eye at a time, looked for with VRSET_EYES on (xr_frames.c fills in the other) */
    int turns_now;             /* ET_*, this frame */
    /* the picture check (vk_compose): a 16x16 grid of each eye of the game's image, copied here */
    VkBuffer pic_buf;
    VkDeviceMemory pic_mem;
    void *pic_ptr;
    uint64_t pic_at_us;
    VkDeviceSize out_bytes;    /* each output buffer's size (a TV output's: 64 KiB pages, xr_tv imports them) */
    VkCommandPool cmd_pool;
    VkCommandBuffer cmd[OUT_MAX];
    VkFence fence[OUT_MAX];
    bool fence_pending[OUT_MAX];
    VkImage scratch;           /* eye_w x eye_h x 2 for scaled / swizzled copies */
    VkDeviceMemory scratch_mem;
    VkFormat scratch_format;
    /* layer pass (shaders/layer.comp): quads, cylinders and projection layers after the first */
    int lp_state;              /* 0 not made yet, 1 ready, -1 unavailable on this device */
    VkSampler lp_sampler;
    VkDescriptorSetLayout lp_set_layout;
    VkPipelineLayout lp_layout;
    VkPipeline lp_pipeline;
    VkDescriptorPool lp_pool;
    VkDescriptorSet lp_sets[OUT_MAX][MAX_LAYER_PASSES];
    /* the player's picture settings (xr_set.h): layer.comp's second pipeline (LOOK = 1) and its values, one
     * block for each output buffer; the filter pass (shaders/filter.comp) and the picture it writes */
    VkPipeline lp_look[LOOKS]; /* by layer.comp's LOOK: 1 bilinear, 2 to 4 an upscaler; made when first picked */
    bool look_bad[LOOKS];
    VkPipeline lp_inset[LOOKS]; /* the same for a quad view's sharp part (INSET = 1), [0] without any LOOK */
    bool inset_bad[LOOKS];
    VkPipeline lp_blind; /* LOOK = 5, the blinders: made when they first close; blind_bad: it can't be */
    bool blind_bad;
    int look_state;            /* 0 not made yet, 1 ready, -1 unavailable */
    VkBuffer look_buf;
    VkDeviceMemory look_mem;
    void *look_ptr;
    gaze_state gaze;           /* the eyes, for the sharp area and quad views (sess_gaze) */
    pthread_mutex_t gaze_lock;
    bool tenbit;               /* the output buffers hold 2_10_10_10 (fixed at the output's start) */
    int fl_state;              /* 0 not made yet, 1 ready, -1 unavailable */
    VkDescriptorSetLayout fl_set_layout;
    VkPipelineLayout fl_layout;
    VkPipeline fl_pipeline;
    VkDescriptorPool fl_pool;
    VkDescriptorSet fl_sets[2];
    VkImage fl_img;            /* fl_w x fl_h x 2 (an eye a layer), RGBA8 display values */
    VkDeviceMemory fl_mem;
    VkImageView fl_view;
    uint32_t fl_w, fl_h;
    bool fl_new;               /* just made: its layout is still undefined */
    /* the menu in the headset (xr_menu.c), made when it is first opened */
    int mn_state;              /* 0 not made yet, 1 made, 2 drawn, -1 unavailable */
    int mn_what;               /* what is drawn in it: PANEL_* (xr_vulkan.c) */
    ps5xr_swapchain mn_sc;     /* its one picture, RGBA8 sRGB; never handed out */
    VkBuffer mn_buf;           /* what the CPU drew, on its way there */
    VkDeviceMemory mn_mem;
    void *mn_ptr;
    uint8_t *mn_px;            /* drawn here first: the buffer may be slow to read back */
    made_state *made;          /* made pictures (xr_made.h), NULL until wanted */
    qsr_state *qsr;            /* QSSR for a game that asks for no upscaler (xr_qssr.h), NULL until wanted */
    float shift_px[2];         /* a pixel of the game's picture in tangents while its frustum is to move within one, else 0 */
    uint32_t shift_n, shift_many; /* the next place, how many there are */
    /* frame timing (PLAN B6): GPU timestamps at xrBeginFrame, at the start of the compositor's
     * work (everything the app sent for the frame done) and at its end */
    VkQueryPool ts_pool;       /* TS_SLOTS x {begin, end, composed} */
    VkCommandBuffer ts_cmd[TS_SLOTS]; /* query reset + begin timestamp, recorded once */
    double ts_ns;              /* nanoseconds a tick */
    uint64_t ts_mask;          /* valid timestamp bits */
    uint32_t ts_slot;          /* slot of the frame begun last */
    bool ts_begun;             /* its begin timestamp is on the queue */
    /* the last frame's numbers, for XR_META_performance_metrics */
    struct {
        bool enabled;          /* xrSetPerformanceMetricsStateMETA */
        float app_cpu_ms;      /* xrWaitFrame returned -> xrEndFrame */
        float app_gpu_ms;      /* GPU, xrBeginFrame -> xrEndFrame */
        float comp_cpu_ms;     /* in xrEndFrame */
        float comp_gpu_ms;     /* the compositor's GPU work */
        uint32_t dropped;      /* frames late or shown again since the previous xrEndFrame */
        uint64_t missed0;
    } perf;
    int out_index;             /* next buffer to fill */
    int shown_index;           /* last buffer submitted, -1 none */
    int mode;                  /* PSVR2_MODE_* */
    /* frames */
    pthread_mutex_t frame_lock;
    uint64_t frame_id;         /* Hmd2 frame of the last xrWaitFrame */
    XrTime frame_display;      /* its predicted display time */
    uint64_t frame_display_us;
    bool begun;
    uint32_t unbegun;          /* frames xrWaitFrame gave out and xrBeginFrame hasn't begun (atomic, two threads) */
    pthread_t wait_thread, begin_thread; /* of the last xrWaitFrame and (begin_known) xrBeginFrame */
    bool begin_known;
    uint32_t begin_late;       /* waits in a row that gave up on it (wait_for_begin); 3 = not held any more */
    uint64_t tm_held;          /* this log window: xrWaitFrame held until the frame before had begun (wait_for_begin) */
    uint64_t frames_ended;
    XrTime last_wait_return;
    double fps;                /* measured, for the debug server */
    uint64_t fps_t0, fps_n;
    uint32_t vis_frames;       /* frames since running, for SYNCHRONIZED -> FOCUSED */
    /* frame timing for the log: time blocked in xrWaitFrame, the app's time
     * from there to xrEndFrame, and xrEndFrame itself */
    uint64_t tm_wait, tm_app, tm_end, tm_n, tm_t0, tm_wait_ret, tm_nap, tm_end_out;
    double busy_cur_us, busy_est_us; /* the game's time per frame without our waits (EMA) */
    double busy_var, busy_peak_us; /* its variance (EMA) and mean + 2 deviations */
    float busy_last[CADENCE_FRAMES]; /* us, the last ones (cadence_fit) */
    uint32_t busy_n;
    /* cadence lock: every frame on the same number of headset refreshes */
    float lock_fps;            /* "lock" setting: 0 off, -1 auto, else frames a second */
    int lock_n;                /* refreshes a frame now; 1 = not locked */
    uint64_t lock_display_us;  /* the refresh the last locked frame was timed for */
    int lock_pending;          /* the cadence the game has fitted since lock_room_since */
    uint64_t lock_room_since;
    uint32_t lock_late;        /* locked frames that missed their refresh, this log window */
    /* this log window's frames by their layers (Puzzling Places 388 "screen flickers sometimes"): the layer list
     * changed from the frame before, none at all (the last picture repeats), composing refused (it repeats too) */
    uint32_t lay_prev, lay_changed, lay_empty, lay_refused, lay_kinds_prev;
    double lock_miss;          /* share of recent locked frames that missed (EMA) */
    uint64_t lock_free_until;  /* after too many misses, no lock before this */
    uint64_t lock_faster_at, lock_hold; /* when it last went faster; how long it isn't tried again after it didn't last */
    uint64_t vb_count0, vb_time0;
    double refresh_us;         /* the headset's refresh, measured from vblanks */
    float tm_last[4];          /* last window's averages (ms): wait, app, end, interval */
    /* recentre when the headset is put back on */
    int last_worn;
    uint64_t off_since_us, recenter_at_us;
    float jump_pos[3], jump_q[4]; /* the head's last sample, for the tracker's relocalising (xr_jump.h) */
    uint64_t jump_t;
    head_sample samples[8];
    uint32_t sample_next;
    /* spaces */
    xpose local;               /* LOCAL origin in tracker space, as the player turned it (sess_turn) */
    bool local_set;
    xpose seat;                /* the same without what "look further" turns on top; its straight ahead at the recentre */
    float ahead_deg, neck_deg;
    struct { XrTime t; xpose at; float low; } was[8]; /* the origin of the last frames, by their display time */
    float low;                 /* metres the player crouches with a button (comfort_low) */
    uint32_t was_next;
    pthread_mutex_t origin_lock; /* around all of these */
    uint64_t local_after_us;
    float floor_y;             /* tracker y of the floor (stage origin height) */
    ps5xr_space *spaces;
    ps5xr_swapchain *swapchains;
    /* input */
    bool attached;
    ps5xr_actionset *attached_sets[16];
    uint32_t attached_count;
    XrPath profile[2];         /* current interaction profile per hand */
    bool options_menu;         /* Options is the left hand's menu button too (xr_input.c one_menu_button) */
    psvr2_controller ctl[2];   /* synced at xrSyncActions */
    uint32_t pose_asks[2][2];  /* how often the game read each hand's grip and aim pose (sess_trigger_told) */
    uint32_t told[2];
    bool told_held[2];
    XrTime told_at[2];
    bool views_told;           /* the eyes the game draws from were logged (sess_views_told) */
    XrTime ctl_time;
    /* controller pose tuning (degrees / metres, from /app0/ps5xr.ini) */
    float grip_pitch_deg, aim_pitch_deg;
    float hand_yaw_deg;        /* both hands turned about their own up, left positive (the app's Hand turn, w29) */
    float grip_offset[3];
    float eye_scale;
    int hand_trackers;         /* created hand trackers; the cameras start on the first */
} ps5xr_session;

/* XR_EXT_hand_tracking: a hand tracker handle. */
typedef struct {
    uint32_t magic;
    ps5xr_session *session;
    int side;                  /* 0 left, 1 right */
} ps5xr_hand_tracker;

/* -- shared helpers ----------------------------------------------------------- */
ps5xr_instance *inst_get(XrInstance h);
ps5xr_session *sess_get(XrSession h);
XrTime xr_now(void);
static inline XrTime us_to_xr(uint64_t us) { return (XrTime)us * 1000; }
static inline uint64_t xr_to_us(XrTime t) { return t <= 0 ? 0 : (uint64_t)(t / 1000); }

void inst_push_event(ps5xr_instance *inst, const void *event, size_t size);
void sess_set_state(ps5xr_session *s, XrSessionState state);
const char *path_str(ps5xr_instance *inst, XrPath path);
XrPath path_get(ps5xr_instance *inst, const char *str);   /* existing or new, 0 on error */

/* tracking */
const head_sample *sess_head(ps5xr_session *s, XrTime time);
void sess_trigger_told(ps5xr_session *s, XrTime time);
bool sess_space_pose(ps5xr_session *s, ps5xr_space *sp, XrTime time, xpose *out, bool *tracked,
                     float lin_vel[3], float ang_vel[3]);
/* The compositor's view of a frame: a space handle's tracker-space pose at `time` (false for a
 * bad handle), and an eye as the headset shows it (tracker-space pose, tangents
 * {left, right, up, down}) for frames without a projection layer. */
bool sess_locate_handle(ps5xr_session *s, XrSpace space, XrTime time, xpose *out);
bool sess_space_stands(ps5xr_session *s, XrSpace space); /* one the game's world stands in: not the head's, not a hand's */
gaze_state sess_gaze(ps5xr_session *s);
void sess_quad_part(ps5xr_session *s, const head_sample *h, int eye, float tan[4]);
void sess_quad_drawn(ps5xr_session *s, XrTime time, int eye, xpose view, float tan[4]);
void sess_eye_view(ps5xr_session *s, XrTime time, int eye, xpose *pose, float tan[4]);
int32_t sess_upscale(gvr_upscale *a); /* the bridge's gvrUpscale (core/upscale.h) */
#ifdef PS5XR_QSSR /* the PC kit's build has it in (pc/wineopenxr/build_unix.sh) */
int32_t qssr_answer(qssr_ask *ask);   /* QSSR's half on the console (core/qssr_ask.h, pc/upscale/qssr/qssr.c) */
int32_t sess_qssr(qssr_ask *ask);     /* the same for the bridge's gvrQssr, with what the player set */
void qssr_stop(void);                 /* its thread gone: before this module goes */
#endif
int32_t menu_window_io(void *io);      /* the bridge's gvrWindow (core/winview.h wv_io, xr_menu.c) */
bool sess_aim_ray(const ps5xr_session *s, int hand, float ray[6]); /* a hand's aim pose as a ray, tracker space */
bool sess_upscaler(void);             /* the game's upscaler runs on ours */
xpose sess_ref_origin(ps5xr_session *s, XrReferenceSpaceType type, XrTime time);
bool sess_room(ps5xr_session *s, float *width, float *depth); /* metres around the stage's middle; false: not known yet */
void sess_room_again(void); /* ask the headset anew at the next question */
void sess_recenter(ps5xr_session *s, bool notify);
void sess_recenter_checks(ps5xr_session *s, uint64_t now);

/* input */
void input_on_attach(ps5xr_session *s);
void input_instance_gone(ps5xr_instance *inst);
void sess_action_gone(const ps5xr_action *a); /* its pose spaces have nothing behind them any more */
/* The profile the controllers are shown as for these sets (xr_input.c: Unreal's one set, its most complete map). */
XrPath input_choose_profile(ps5xr_instance *inst, ps5xr_actionset *const *sets, uint32_t count);
bool input_pose_binding(ps5xr_session *s, ps5xr_action *a, XrPath sub, int *hand, int *kind);
void input_sync_controllers(ps5xr_session *s, XrTime time);

/* vulkan / compositor */
XrResult vk_session_init(ps5xr_session *s, const XrGraphicsBindingVulkanKHR *binding);
/* the compositor's own, for its other passes (xr_qssr.c) */
void vk_tangents(const XrFovf *f, float t[4]); /* {left, right, up, down}, positive for an ordinary eye */
XrResult vk_sub_image(const XrSwapchainSubImage *si, ps5xr_swapchain **out);
VkImageView vk_sc_view(ps5xr_session *s, ps5xr_swapchain *sc, uint32_t index); /* all its layers; NULL: none can be made */
int vk_decode_flag(VkFormat f); /* not 0: it holds display values that nothing decodes */
void vk_image_barriers(ps5xr_session *s, VkCommandBuffer cb, VkImage img, uint32_t layer, uint32_t layers, VkImageLayout from,
                       VkImageLayout to, VkAccessFlags src_access, VkAccessFlags dst_access, VkPipelineStageFlags src_stage,
                       VkPipelineStageFlags dst_stage);
int32_t vk_memory_type(ps5xr_session *s, uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags prefer);
void vk_session_destroy(ps5xr_session *s);
XrResult vk_output_start(ps5xr_session *s);
/* xr_tv.c: the output on the TV for capture encoders (psvr2_info.tv_output) */
int tv_start(ps5xr_session *s, PFN_vkGetInstanceProcAddr gipa);
int tv_mode(ps5xr_session *s, PFN_vkGetInstanceProcAddr gipa, uint32_t *w, uint32_t *h);
int tv_present(ps5xr_session *s, int buf); /* -1: skipped, the TV still shows the last frame */
void tv_stop(ps5xr_session *s);
void vk_frame_begin(ps5xr_session *s); /* the begin timestamp, on the app's queue */
XrResult vk_compose(ps5xr_session *s, const XrFrameEndInfo *info, int *buf_out,
                    float tan_l[4], float tan_r[4], xpose view_pose[2], XrSpace *view_space);
void vk_swapchain_destroy_all(ps5xr_session *s);

void eye_size(uint32_t *w, uint32_t *h);
void eye_size_at(float scale, uint32_t *w, uint32_t *h);
float output_scale(void);
float output_scale_for(const char *app);
float output_learn(const char *app, float scale, double app_ms, double comp_ms, double frame_ms, double refresh_ms,
                   float least, bool playing);
/* how the headset runs for a tile's refresh: always at 120 Hz, the game on all of it or on 60 (xr_instance.c) */
/* the app still ends frames (a loading screen with no picture is not a render failure: xr_instance.c) */
bool probe_loop_alive(uint64_t now, uint64_t last_end_out);
int refresh_mode(const char *asked);
double cadence_miss(double share, bool late, bool made);
int cadence_fit_made(double peak_us, double gpu_us, double refresh_us);
uint64_t cadence_hold(uint64_t last, bool lasted);
uint32_t cadence_late(const float *us, uint32_t n, double refresh_us, int k);
int cadence_fit(const float *us, uint32_t n, double gpu_us, double refresh_us, int most); /* xr_session.c */
float output_next(float scale, double app_ms, double comp_ms, double frame_ms, double refresh_ms, int *holds,
                  int *could);
/* xr_instance.c: the output warp's strength, and the size apps are told to render: the largest
 * each game renders, found over its launches (render_probe_*) */
float warp_strength(void);
void render_size(const char *app, uint32_t *w, uint32_t *h);
void render_size_asked(const char *game, uint32_t ask_w, uint32_t ask_h, uint32_t *w, uint32_t *h);
uint32_t view_px(const ps5xr_instance *inst, uint32_t w); /* xr_session.c: a picture's width at the game's view_width */
void render_probe_frame(uint64_t frames);
/* the app's frame-loop calls (in = 0 on entry, 1 on return with rc), for the line when its frames stop */
/* the app's calls the frame-stop line reports (render_probe_call); the swapchain ones because Batman: Arkham VR
 * 363/369 stopped inside OpenComposite's Submit after xrBeginFrame with no xrEndFrame following */
enum { PROBE_CALL_WAIT, PROBE_CALL_BEGIN, PROBE_CALL_END, PROBE_CALL_POLL, PROBE_CALL_ACQUIRE, PROBE_CALL_WAIT_IMAGE,
       PROBE_CALL_RELEASE, PROBE_CALL_N };
void render_probe_call(int which, int out, int rc);
void render_learn_speed(const char *app, double app_gpu_ms, double comp_gpu_ms, double frame_ms, double refresh_ms);
void render_probe_start(void);
uint32_t texture_limit_at(uint64_t left, bool ran_out_before);

/* config (/app0/ps5xr.ini) */
float cfg_float(const char *key, float def);
/* The picture check: every picture_check seconds (ps5xr.ini, 10; 0 = every frame) the compositor logs the mean and
 * brightest luma (0-255) of a 16x16 grid of what each eye of the game drew and of what PS5XR sent. A black headset
 * then says whether the game drew black or the picture was lost on the way (78 reports said only "black"). */
#define PIC_GRID 16
typedef struct {
    uint64_t frame;
    float out_mean[2], src_mean[2];
    uint8_t out_max[2], src_max[2];
    int src_read; /* 0: the game's format or sample count can't be read this way */
} picture_check;
extern picture_check g_picture;
/* luma of one pixel of a format the check reads, 0-255 (sRGB-encoded); -1 for a format it doesn't */
int pic_luma(VkFormat f, const uint8_t *px);
/* bytes a pixel of that format takes in the check's buffer, 0 when it isn't read */
uint32_t pic_bytes(VkFormat f);
const char *cfg_str(const char *key, const char *def);
int vk_device_local_budget(uint64_t *used, uint64_t *budget);
void vk_heaps_text(char *out, size_t cap);
/* one more output buffer of `bytes` leaves the game 512 MB in both memories; else why, with the numbers (xr_vulkan.c) */
bool output_room(uint64_t bytes, uint64_t largest, int known, uint64_t used, uint64_t budget, char *why, size_t cap);

/* debug server */
void debug_start(void);
void debug_stop(void); /* x_DestroyInstance: joins the debug server, the runtime may be unloaded next */
ps5xr_session *debug_session(void);
void debug_set_session(ps5xr_session *s);
