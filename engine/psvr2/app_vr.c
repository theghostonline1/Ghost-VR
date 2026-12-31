/* SPDX-License-Identifier: GPL-3.0-or-later
 * Ghost VR native PS5 display owner. Ported from Ghostlight app/src/app_vr.c
 * and PS5VR's checked startup. PS5 React supplies the TV canvas. One owner
 * on one thread opens and samples the actual device, paces stereo, and
 * leaves VR mode before releasing any registered images. No guest session.
 */
#include "focus.h"
#include "agc/loft_gpu.h"
#include "ghostlight/vr_sense_contact.h"
#include "sense_seen.h"
#include "device.h"
#include "ghostlight/eng_vr_density.h"
#include "scanout.h"
#include "standin.h"
#include <time.h>

uint64_t sceKernelGetProcessTime(void);
int sceKernelUsleep(unsigned usec);
int sceKernelReleaseDirectMemory(int64_t offset,size_t bytes);
enum { VR_IMAGES=3, FRAME_US=16667 };

static gw_video *loft_request;
static struct {
    int user,hmd,vh;
    bool opened,tracker_on,hmd_registered,loaded,active,registered,enabled;
    void *tracker_work,*work,*display,*tables;
    psvr2_info info;
    uint64_t next_try,next_begin,frame,display_time;
    bool frame_open;
    uint32_t width,height;
    _Alignas(16) uint8_t layers[VR_IMAGES][0x130];
    struct {void *layers;uint32_t count,pad;} sets[VR_IMAGES];
    bool density;
} H={.user=-1,.hmd=-1,.vh=-1};
static struct {
    int sense[2],registered[2];
    uint8_t analog[2];
    uint64_t next_open_try,menu_at[2],tap_until[2];
    bool held[2],recenter,quality_seen;
} P={.sense={-1,-1}};

/* A press being timed ends when its input surface goes away. Use the
 * next real release to arm Options again, including after a takeover. */
static void suspend_buttons(void)
{
    P.recenter=false;
    for(int i=0;i<2;i++){
        P.menu_at[i]=P.tap_until[i]=0;
        P.held[i]=true;
    }
}

/* A PS5 React title changes its filesystem view before the first screen.
 * The library paths are available at entry, unlike the later UI callback.
 * Keep the two process-lifetime handles, just as the video hosts do. */
static struct {
    int attempted, hmd, tracker, hmd_ready, tracker_ready;
    int initialized;
    _Alignas(8) uint8_t tracker_params[0x48];
} loft_modules = {.hmd = -1, .tracker = -1};

static void loft_stage(const char *name,int rc)
{
    if (loft_request) gw_status(loft_request,name,rc);
}

// Optional HMD2 social screen. Same ABI and option as Ghostlight's
// mirror_apply. The reprojection service owns the TV while mirroring.
static SizeAlign (*mirror_work_size)(void),(*mirror_display_size)(void);
static int (*mirror_option)(const void *),(*mirror_enable)(const void *),(*mirror_disable)(void);
static slot_t mirror_slots[]={
    {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign",(void **)&mirror_work_size},
    {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign",(void **)&mirror_display_size},
    {"sceHmd2ReprojectionSetMirroringOption",(void **)&mirror_option},
    {"sceHmd2ReprojectionEnableMirroring",(void **)&mirror_enable},
    {"sceHmd2ReprojectionDisableMirroring",(void **)&mirror_disable}
};
static struct {
    bool available,on;
    int rc;
    void *work,*display;
    uint64_t retry;
} mirror;

// Optional device functions. Failure never makes the display unavailable.
static int (*sceHmd2GazeGetResult)(const void *,void *);
static int (*sceHmd2InternalGazeStart)(void);
static int (*sceHmd2InternalGazeStop)(void);
static slot_t gaze_slots[]={
    {"sceHmd2GazeGetResult",(void **)&sceHmd2GazeGetResult},
    {"sceHmd2InternalGazeStart",(void **)&sceHmd2InternalGazeStart},
    {"sceHmd2InternalGazeStop",(void **)&sceHmd2InternalGazeStop}
};
static bool gaze_available,gaze_started;
static bool really_worn;   /* the sensor itself: the eye tracker never starts for a stand-in */
static uint64_t retry_gaze;
static vr_density_clock gaze_clock;
static int gaze_rc;

// Keep only the device return code. Invalid or stale samples are counted
// as fixed frames, even if the device call succeeded.
int gv_loft_gaze_status(void){return gaze_available?gaze_rc:-1;}

void gv_loft_end_gaze(void)
{
    if(gaze_started && !sceHmd2InternalGazeStop())gaze_started=false;
    gaze_clock=(vr_density_clock){0};
}

bool gv_loft_gaze(uint64_t now,const psvr2_pose *head,const psvr2_pose eyes[2],
                  const float fov[2][4],float uv[2][2])
{
    if(!gaze_available || !really_worn || !H.active || !H.density || now<retry_gaze)return false;
    if(!gaze_started){
        gaze_rc=sceHmd2InternalGazeStart();
        if(gaze_rc){retry_gaze=now+1000000;return false;}
        gaze_started=true;
    }
    _Alignas(8) uint8_t result[56]={56};
    _Alignas(8) uint32_t request[4]={16,(uint32_t)H.hmd,0,0};
    gaze_rc=sceHmd2GazeGetResult(request,result);
    return !gaze_rc &&
           loft_gaze_focus(result,&gaze_clock,now,head,eyes,fov,uv);
}

void gv_loft_preload(void)
{
    if (loft_modules.attempted) return;
    loft_modules.attempted = 1;
    loft_modules.hmd = load_sysmodule(SYSMODULE_HMD2, "libSceHmd2");
    loft_modules.hmd_ready = loft_modules.hmd >= 0 &&
        !resolve_module(loft_modules.hmd, "libSceHmd2.sprx", kHmd2Slots, COUNT(kHmd2Slots),
                        klibSceHmd2Tables, COUNT(klibSceHmd2Tables));
    mirror.available = loft_modules.hmd_ready &&
        !resolve_module(loft_modules.hmd,"libSceHmd2.sprx",mirror_slots,COUNT(mirror_slots),
                        klibSceHmd2Tables,COUNT(klibSceHmd2Tables));
    gaze_available = loft_modules.hmd_ready &&
        !resolve_module(loft_modules.hmd,"libSceHmd2.sprx",gaze_slots,COUNT(gaze_slots),
                        klibSceHmd2Tables,COUNT(klibSceHmd2Tables));
    loft_modules.tracker = load_sysmodule(SYSMODULE_VRTRACKER2, "libSceVrTracker2");
    loft_modules.tracker_ready = loft_modules.tracker >= 0 &&
        !resolve_module(loft_modules.tracker, "libSceVrTracker2.sprx", kVrTracker2Slots, COUNT(kVrTracker2Slots),
                        klibSceVrTracker2Tables, COUNT(klibSceVrTracker2Tables));
}

static int loft_register_tracker(void)
{
    int rc = sceVrTracker2RegisterDevice(0,H.hmd);
    H.hmd_registered = rc == 0;
    if(loft_request)loft_request->tracker_ready=H.hmd_registered && H.tracker_on;
    for (int i=0;i<2;i++) {
        if (P.sense[i] < 0) continue;
        int pad_rc = rc ? rc : sceVrTracker2RegisterDevice(i ? 1 : 2,P.sense[i]);
        P.registered[i] = pad_rc == 0;
        if (loft_request) loft_request->register_rc[i] = pad_rc;
    }
    P.next_open_try = 0;
    return rc;
}



uint64_t psvr2_now_us(void) {return sceKernelGetProcessTime();}

static void *direct_alloc(size_t bytes,size_t alignment)
{
    if(!bytes || bytes>SIZE_MAX-65535)return NULL;
    bytes=(bytes+65535)&~(size_t)65535;
    if(alignment<65536)alignment=65536;
    void *block=NULL;
    int64_t offset=0;
    if(sceKernelAllocateDirectMemory(0,(int64_t)sceKernelGetDirectMemorySize(),bytes,alignment,12,&offset))return NULL;
    if(sceKernelMapDirectMemory(&block,bytes,0x33,0,offset,alignment)){
        sceKernelReleaseDirectMemory(offset,bytes);
        return NULL;
    }
    memset(block,0,bytes);
    return block;
}

// Only the headset worker calls this. Keep process-lifetime allocations
// alongside the existing HMD2 reprojection buffers across wear cycles.
bool gv_loft_mirror(bool visible)
{
    if(!mirror.available){mirror.rc=-1;return false;}
    if(!visible){
        mirror.retry=0;
        if(mirror.on){
            int rc=mirror_disable();
            if(rc)mirror.rc=rc;
            else mirror.on=false;
        }
        return false;
    }
    if(mirror.on)return true;
    const uint64_t now=psvr2_now_us();
    if(now<mirror.retry)return false;
    mirror.retry=now+250000;
    if(!mirror.work){
        SizeAlign w=mirror_work_size();
        mirror.work=direct_alloc(w.size,w.align);
    }
    if(!mirror.display){
        SizeAlign d=mirror_display_size();
        mirror.display=direct_alloc(d.size,d.align);
    }
    if(!mirror.work || !mirror.display){mirror.rc=-2;return false;}
    uint32_t options[8]={1};
    void *params[2]={mirror.work,mirror.display};
    mirror.rc=mirror_option(options);
    if(!mirror.rc)mirror.rc=mirror_enable(params);
    mirror.on=mirror.rc==0;
    return mirror.on;
}
int gv_loft_mirror_status(void){return mirror.rc;}

/* Ghostlight open_device / app_vr_watch. Only a wear read is needed on TV.
 * Do not touch the compositor, tracking or controller registration here. */
static bool open_device(gw_video *v)
{
    loft_request=v;
    if(H.opened){v->headset_open=true;return true;}
    const uint64_t now=psvr2_now_us();
    if(now<H.next_try)return false;
    H.next_try=now+2000000;
    gv_loft_preload();
    if(!loft_modules.hmd_ready || !loft_modules.tracker_ready){
        loft_stage(!loft_modules.hmd_ready?"headset-module":"tracker-module",-1);
        return false;
    }
    if(gw_status(v,"user",sceUserServiceGetInitialUser(&H.user)) || H.user<0)return false;
    if(!loft_modules.initialized){
        uint8_t init[16]={0};
        if(gw_status(v,"headset-init",sceHmd2Initialize(init)))return false;
        loft_modules.initialized=1;
    }
    H.hmd=sceHmd2Open(H.user,0,0,NULL);
    if(H.hmd<0){loft_stage("headset-open",H.hmd);return false;}
    H.opened=v->headset_open=true;
    return true;
}

/* A console run stands in for the player (core/standin.h), as in the games: its file, read once a second. */
static bool standin_live(uint64_t now)
{
    static uint64_t checked;
    static bool live;
    if(checked && now-checked<1000000)return live;
    checked=now;
    char text[128]={0};
    FILE *f=fopen(STANDIN_FILE,"r");
    if(f){fread(text,1,sizeof text-1,f);fclose(f);}
    return live=f && standin_text_live(text,(long long)time(NULL));
}

static int read_wear(gw_video *v)
{
    _Alignas(16) uint8_t info[256]={0};
    const int rc=sceHmd2GetDeviceInformation(info);
    v->wear_valid=rc==0;
    really_worn=v->wear_valid && info[20];
    v->worn=really_worn || (v->wear_valid && standin_live(psvr2_now_us()));
    if(rc){loft_stage("wear-read",rc);return -1;}
    memcpy(&v->device_status,info,4);
    if(info[21])H.info.ipd=info[21]*.001f;
    return v->worn;
}

int gv_loft_watch(gw_video *v)
{
    if(!open_device(v))return -1;
    const int worn=read_wear(v);
    if(worn>=0)loft_stage(worn?"headset-worn":"headset-unworn",0);
    return worn;
}

/* Two independent results. Losing the system read never masks a real
 * removal. An overlay is distinct from a takeover or a boundary warning. */
int gv_loft_visible(gw_video *v)
{
    _Alignas(16) uint8_t status[256]={0};
    const int worn=read_wear(v);
    const int rc=sceSystemServiceGetStatus(status);
    v->status_valid=rc==0;
    v->ui_overlay=!rc && status[4];
    /* "Put on your VR headset" never goes away for a stand-in. */
    v->vr_screen=!rc && status[5] && !(v->worn && !really_worn);
    v->outside=!rc && status[8];
    v->play_area_screen=v->vr_screen || v->outside;
    v->system_screen=v->ui_overlay || v->play_area_screen;
    if(worn<=0 || rc || v->system_screen)suspend_buttons();
    if(worn<0)return 0;
    if(!worn)loft_stage("headset-unworn",0);
    else if(rc)loft_stage("system-status",rc);
    else if(v->system_screen)loft_stage(v->outside?"boundary":v->vr_screen?"system-screen":"overlay",0);
    return worn && !rc && !v->system_screen;
}

static int completed_flip(uint64_t *count,uint64_t *marker)
{
    uint64_t status[16]={0};
    int (*volatile read_status)(int,void *)=sceVideoOutGetFlipStatus;
    const int rc=read_status && H.active?read_status(H.vh,status):-1;
    if(!rc){*count=status[0];*marker=status[3];}
    return rc;
}

/* Ghostlight setup(). Tracker and compositor survive ordinary transitions
 * back to TV. */
int gv_loft_open_device(gw_video *v)
{
    if(!v || H.active)return GW_BUSY;
    if(!open_device(v))return GW_NO_DEVICE;
    v->flip_status=completed_flip;
    if(!H.loaded){
        float fov[16]={0};
        if(gw_status(v,"headset-fov",sceHmd2GetFieldOfViewWithoutHandle(fov)))return GW_NO_DEVICE;
        for(int i=0;i<4;i++)if(!(fov[i]>.01f && fov[i]<10.f))return GW_NO_LENS;
        memcpy(H.info.fov,fov,sizeof H.info.fov);
        H.info.panel_w=2000;
        H.info.panel_h=2040;
        if(!H.info.ipd)H.info.ipd=.064f;
        if(!H.tracker_on){
            uint32_t param[8]={0x20,0},sizes[8]={0};
            if(gw_status(v,"tracker-query",sceVrTracker2QueryMemory(param,sizes)) || !sizes[1])return GW_TRACKING;
            if(!H.tracker_work)H.tracker_work=direct_alloc(sizes[1],sizes[2]);
            if(!H.tracker_work){loft_stage("tracker-memory",-1);return GW_TRACKING;}
            uint8_t *ip=loft_modules.tracker_params;
            memset(ip,0,0x48);
            *(uint32_t *)(ip+0x00)=0x48;
            *(int32_t *)(ip+0x08)=700;
            *(int32_t *)(ip+0x0c)=700;
            *(uint64_t *)(ip+0x10)=0x1f00;
            *(uint64_t *)(ip+0x18)=0x1f00;
            *(void **)(ip+0x20)=H.tracker_work;
            *(uint32_t *)(ip+0x28)=sizes[1];
            *(uint32_t *)(ip+0x2c)=sizes[2];
            if(gw_status(v,"tracker-init",sceVrTracker2Initialize(ip)))return GW_TRACKING;
            H.tracker_on=true;
        }
        if(!H.hmd_registered && gw_status(v,"tracker-register",loft_register_tracker()))return GW_TRACKING;
        const SizeAlign wb=sceHmd2ReprojectionQueryBufferSizeAlign();
        const SizeAlign db=sceHmd2ReprojectionQueryDisplayBufferSizeAlign();
        if(!H.work)H.work=direct_alloc(wb.size,wb.align);
        if(!H.display)H.display=direct_alloc(db.size,db.align);
        if(!H.work || !H.display){loft_stage("projection-memory",-1);return GW_RENDER_FAILED;}
        _Alignas(16) uint8_t rp[72]={0};
        *(void **)(rp+0x00)=H.work;
        *(void **)(rp+0x08)=H.display;
        *(uint32_t *)(rp+0x10)=256;
        *(int32_t *)(rp+0x14)=0x1f00;
        *(uint32_t *)(rp+0x18)=1;
        if(gw_status(v,"projection-init",sceHmd2ReprojectionInitialize(rp,NULL)))return GW_RENDER_FAILED;
        H.loaded=true;
    }
    if(!H.tracker_on || !H.hmd_registered)return GW_TRACKING;
    v->tracker_ready=true;
    return GW_READY;
}
void psvr2_get_info(psvr2_info *out){*out=H.info;}

static int sample(int handle,uint64_t time,uint8_t result[0x400])
{
    _Alignas(16) uint8_t query[0x20]={0};
    *(uint32_t *)query=0x20;
    memcpy(query+4,&handle,sizeof handle);
    memcpy(query+0x10,&time,sizeof time);
    memset(result,0,0x400);
    return sceVrTracker2GetResult(query,result);
}
static bool read_pose(psvr2_pose *p,const uint8_t *data)
{
    memcpy(p->pos,data,12);
    memcpy(p->quat,data+0x10,16);
    float n=0;
    for(int k=0;k<4;k++)n+=p->quat[k]*p->quat[k];
    if(!(n>.8f && n<1.2f))return false;
    const float inv=1.f/sqrtf(n);
    for(int k=0;k<4;k++)p->quat[k]*=inv;
    return gw_pose_ok(p);
}

/* One predicted device sample and both optical rotations, exactly the
 * pose that will be passed to SetParam. No injected or fallback viewer. */
int psvr2_head(uint64_t at,psvr2_pose *head,psvr2_pose eyes[2],float lv[3],float av[3])
{
    if(!H.hmd_registered)return 0;
    _Alignas(16) uint8_t result[0x400];
    if(sample(H.hmd,at,result) || !*(uint32_t *)(result+4))return 0;
    psvr2_pose q;
    if(!read_pose(&q,result+0x60))return 0;
    if(eyes && (!read_pose(eyes,result+0xa0) || !read_pose(eyes+1,result+0xe0)))return 0;
    if(head)*head=q;
    if(lv)memcpy(lv,result+0x80,12);
    if(av)memcpy(av,result+0x90,12);
    return 1;
}

static void controllers_open(void)
{
    uint64_t now=psvr2_now_us();
    if(now<P.next_open_try || !H.tracker_on)return;
    P.next_open_try=now+2000000;
    for(int i=0;i<2;i++){
        if(P.registered[i])continue;
        int pad=scePadGetHandle(H.user,i?4:3,0);
        if(pad<0)pad=scePadOpen(H.user,i?4:3,0,NULL);
        if(pad<0)continue;
        P.sense[i]=pad;
        int rc=sceVrTracker2RegisterDevice(i?1:2,pad);
        P.registered[i]=rc==0;
        if(loft_request)loft_request->register_rc[i]=rc;
    }
}

void psvr2_poll(void){controllers_open();}
int psvr2_take_recenter(void){const bool request=P.recenter;P.recenter=false;return request;}

void psvr2_get_controller(int side,uint64_t at,psvr2_controller *c)
{
    *c=(psvr2_controller){0};
    if(side<0 || side>1 || !H.active)return;
    if(P.sense[side]<0)return;
    _Alignas(16) uint8_t state[0x68]={0};
    int (*volatile read_state)(int,void *)=scePadVrControllerReadState;
    const int ok=read_state && read_state(P.sense[side],state)==0;
    uint32_t b;
    memcpy(&b,state,sizeof b);
    const vr_sense_contact contact=vr_sense_decode(state,ok,b,P.analog+side);
    if(contact.suppressed){
        P.menu_at[side]=P.tap_until[side]=0;
        P.held[side]=true;
        return;
    }
    c->source=c->connected=1;
    c->touches=contact.touches;
    c->trigger=contact.analog?contact.trigger/255.f:(float)!!(b&0x300u);
    if(c->trigger>=.55f)c->buttons|=PSVR2_BTN_TRIGGER;
    if(b&(VRM_PAD_L1|VRM_PAD_R1)){c->grip=1;c->buttons|=PSVR2_BTN_GRIP;}
    if(b&(VRM_PAD_L3|VRM_PAD_R3))c->buttons|=PSVR2_BTN_STICK;
    if(b&VRM_PAD_CROSS)c->buttons|=PSVR2_BTN_A;
    if(b&VRM_PAD_CIRCLE)c->buttons|=PSVR2_BTN_B;
    if(b&VRM_PAD_SQUARE)c->buttons|=PSVR2_BTN_X;
    if(b&VRM_PAD_TRIANGLE)c->buttons|=PSVR2_BTN_Y;
    const uint64_t now=psvr2_now_us();
    if(b&(side?8u:1u)){
        if(!P.menu_at[side])P.menu_at[side]=now;
        if(!P.held[side] && now-P.menu_at[side]>=1000000){
            P.held[side]=true;P.recenter=true;
        }
    }else{
        if(P.menu_at[side] && !P.held[side])P.tap_until[side]=now+150000;
        P.menu_at[side]=0;
        P.held[side]=false;
    }
    if(now<P.tap_until[side])c->buttons|=PSVR2_BTN_MENU;
    if(state[4] || state[5]){
        c->stick[0]=(state[4]-128)/127.f;
        c->stick[1]=(128-state[5])/127.f;
    }
    if(!P.registered[side])return;
    _Alignas(16) uint8_t result[0x400];
    const int rc=sample(P.sense[side],at,result);
    if(loft_request)loft_request->controller_rc[side]=rc;
    if(rc || !*(uint32_t *)(result+4) || !read_pose(&c->pose,result+0x60))return;
    int quality;
    memcpy(&quality,result+0x1c,4);
    P.quality_seen|=sense_quality_says(quality)!=0;
    c->tracked=sense_has_place(quality,P.quality_seen,c->pose.pos,c->pose.quat);
}

/* Linear software targets and per-slot HMD density maps. AGC colour
 * buffers use a separate tiled descriptor. */
static void image_descriptor(uint32_t out[8],const void *address,uint32_t w,uint32_t h,bool table)
{
    const uintptr_t gpu=(uintptr_t)address;
    memset(out,0,32);
    out[0]=(uint32_t)(gpu>>8);
    out[1]=(uint32_t)(gpu>>40)|((table?22u:56u)<<20)|(((w-1)&3u)<<30);
    out[2]=(((w-1)>>2)&0xfffu)|((h-1)<<14);
    out[3]=table?(4u|(8u<<28)):(4u|(5u<<3)|(6u<<6)|(7u<<9)|(9u<<28));
    if(table)out[5]=0x00700000;
}

/* Update only the slot associated with the current BeginFrame, never a
 * single global mapping table shared with an in-flight stereo pair. */
void gv_loft_write_density(int slot,int eye,const vr_density_eye *plan)
{
    if(!H.density)return;
    for(int axis=0;axis<2;axis++){
        float *table=(float *)H.tables+((slot*2+eye)*2+axis)*16384;
        vr_density_axis band=axis?plan->y:plan->x;
        vr_density_table(table,band);
        gv_flush_display(table,(size_t)band.size*sizeof(float));
    }
}

static bool density_maps(uint32_t width,uint32_t height)
{
    vr_density_eye plan;
    const float centre[2]={.5f,.5f};
    if(!vr_density_plan(width,height,centre,&plan))return false;
    if(!H.tables)H.tables=direct_alloc(VR_IMAGES*4*65536,65536);
    if(!H.tables)return false;
    for(int i=0;i<VR_IMAGES*4;i++){
        float *table=(float *)H.tables+i*16384;
        const vr_density_axis axis=i%2?plan.y:plan.x;
        vr_density_table(table,axis);
        gv_flush_display(table,(size_t)axis.size*sizeof *table);
    }
    return true;
}

/* Ghostlight stop_presentation: stop sampling before unregistering,
 * keep tracker and compositor until application shutdown. */
void psvr2_output_stop(void)
{
    gv_loft_mirror(false);
    gv_loft_end_gaze();
    suspend_buttons();
    H.active=false;
    H.frame_open=false;
    H.next_begin=0;
    int disable=0,unbind=0,close_rc=0;
    if(H.enabled){
        disable=sceHmd2ReprojectionDisableVrMode();
        if(!disable){H.enabled=false;mirror.on=false;}
    }
    if(H.vh>=0){
        if(H.registered){
            for(int i=0;i<50;i++){
                unbind=sceVideoOutUnregisterBuffers(H.vh,0);
                if(unbind!=VO_BUSY)break;
                sceKernelUsleep(10000);
            }
            if(!unbind)H.registered=false;
        }
        close_rc=sceVideoOutClose(H.vh);
        if(!close_rc){H.vh=-1;H.registered=false;}
    }
    if(loft_request){
        loft_request->disable_rc=disable;
        loft_request->unbind_rc=unbind;
        loft_request->port_rc=close_rc;
        loft_request->output_ready=false;
    }
}

/* Ghostlight app_vr_start with PS5VR's checked configure + half-rate
 * transition. An unsuccessful density registration retries standard layers
 * in the same session, without toggling the headset on and off. */
int gv_loft_output_start(uint32_t w,uint32_t h,void *const *images,int count,int mode,bool tiled)
{
    if(!H.loaded || H.active || H.vh>=0 || H.enabled || count!=VR_IMAGES ||
       mode!=PSVR2_MODE_120_HALF || !w || !h || w>8192 || h>16384)return -1;
    H.width=w;H.height=h;
    H.density=density_maps(w,h);
    if(gw_status(loft_request,"vr-mode",sceHmd2ReprojectionEnableVrMode(VR_MODE_120HZ)))return -1;
    H.enabled=true;
    H.vh=sceVideoOutOpen(0xff,32,0,NULL);
    if(H.vh<0){loft_stage("vr-port",H.vh);goto fail;}
    vo_buffer_t buffers[VR_IMAGES]={0};
    memset(H.layers,0,sizeof H.layers);
    for(int i=0;i<count;i++){
        uint8_t *layer=H.layers[i];
        *(uint32_t *)layer=0x10;
        if(tiled){
            if(loft_gpu_target((uint32_t *)(layer+0x04),images[i])){loft_stage("agc-target",-1);goto fail;}
        }else image_descriptor((uint32_t *)(layer+0x04),images[i],2*w,h,false);
        memcpy(layer+0x24,layer+0x04,32);
        if(H.density){
            layer[0x44]=1;
            for(int e=0;e<2;e++)for(int k=0;k<2;k++)
                image_descriptor((uint32_t *)(layer+0x48+e*0x60+k*0x20),
                                 (float *)H.tables+(i*4+e*2+k)*16384,k?h:w,1,true);
        }
        H.sets[i].layers=layer;H.sets[i].count=1;
        buffers[i].data=&H.sets[i];
    }
    vo_attribute_t attr={0};
    sceVideoOutSetBufferAttribute2(&attr,0x8000000000000000ull,0,2*w,h,0,0,0);
    int rc=sceVideoOutRegisterBuffers2(H.vh,0,0,buffers,count,&attr,0x10,NULL);
    if(rc && H.density){
        H.density=false;
        for(int i=0;i<count;i++)memset(H.layers[i]+0x44,0,sizeof H.layers[i]-0x44);
        rc=sceVideoOutRegisterBuffers2(H.vh,0,0,buffers,count,&attr,0x10,NULL);
    }
    if(gw_status(loft_request,"vr-buffers",rc))goto fail;
    H.registered=true;
    if(gw_status(loft_request,"vr-configure",sceVideoOutConfigureOutput(H.vh,VR_MODE_120HZ,NULL,NULL,0)))goto fail;
    if(gw_status(loft_request,"vr-rate",sceHmd2ReprojectionSetRenderConfig(1,0,0)))goto fail;
    H.active=true;
    suspend_buttons();
    H.next_begin=0;
    H.frame_open=false;
    loft_request->linear_output=!H.density;
    return 0;
fail:
    psvr2_output_stop();
    return -1;
}

/* Ghostlight app_vr_wait_slot, 120 Hz output at 60 rendered pairs/s.
 * BeginFrame is nonblocking. Follow the fixed clock, restarting after
 * a missed slot. Never advance the frame ID on a rejected BeginFrame. */
int psvr2_begin_frame(uint64_t frame,uint64_t *at)
{
    if(!H.active || !at || H.frame_open)return -1;
    uint64_t now=psvr2_now_us();
    if(H.next_begin>now && H.next_begin-now<=FRAME_US+1){
        sceKernelUsleep((unsigned)(H.next_begin-now));
        now=H.next_begin;
    }
    bool continuous=H.next_begin && now<H.next_begin+FRAME_US;
    H.next_begin=(continuous?H.next_begin:now)+FRAME_US;
    int rc=sceHmd2ReprojectionBeginFrame(frame);
    for(int n=0;rc==VR_QUEUE_FULL && n<40;n++){
        sceKernelUsleep(1000);
        rc=sceHmd2ReprojectionBeginFrame(frame);
    }
    if(rc){loft_stage("begin-frame",rc);return rc;}
    H.frame_open=true;
    H.frame=frame;
    H.display_time=0;
    if(sceHmd2ReprojectionGetPredictedDisplayTime(frame,&H.display_time))H.display_time=0;
    *at=H.display_time;
    return 0;
}

/* Ghostlight submit(): the physical device pose and time go to HMD2,
 * independent of the saved front, eye projection and any hand movement. */
int psvr2_submit(int index,uint64_t frame,uint64_t at,const psvr2_pose *head,
                 const float left[4],const float right[4])
{
    if(!H.active || !H.frame_open || frame!=H.frame || at!=H.display_time || (unsigned)index>=VR_IMAGES)return -1;
    H.frame_open=false;
    static _Alignas(16) uint8_t layer[0x148];
    struct {void *layers; int32_t count,pad; void *ext;} param={layer,1,0,NULL};
    uint32_t *u=(uint32_t *)layer;
    memset(layer,0,sizeof layer);
    u[0]=0x10;
    u[2]=u[4]=H.width*2;u[3]=u[5]=H.height;
    u[6]=0x92;u[7]=0x00fff000;u[8]=0x05500000;
    u[10]=u[14]=u[16]=H.width;u[11]=u[15]=H.height;
    memcpy(layer+0x48,left,16);memcpy(layer+0x58,right,16);
    memcpy(layer+0x68,head->pos,12);memcpy(layer+0x74,head->quat,16);
    memcpy(layer+0x88,&at,8);memcpy(layer+0x90,&frame,8);
    u[0x98/4]=100;
    u[0xa0/4]=u[0xa8/4]=H.width;u[0xa4/4]=u[0xac/4]=H.height;
    const int param_rc=sceHmd2ReprojectionSetParam((uint32_t)index,frame,&param,NULL);
    const int flip_rc=sceVideoOutSubmitFlip(H.vh,index,2,(int64_t)frame);
    if(param_rc || flip_rc)loft_stage(param_rc?"vr-param":"vr-flip",param_rc?param_rc:flip_rc);
    return param_rc?param_rc:flip_rc;
}

/* Called on this same worker before the TV graphics context is destroyed. */
void psvr2_shutdown(void)
{
    if(H.active || H.enabled || H.vh>=0)psvr2_output_stop();
    if(H.enabled || H.vh>=0)return;
    for(int i=0;i<2;i++){
        if(P.registered[i])sceVrTracker2UnregisterDevice(P.sense[i]);
        P.registered[i]=0;
    }
    if(H.hmd_registered && !sceVrTracker2UnregisterDevice(H.hmd))H.hmd_registered=false;
    if(H.tracker_on){
        int rc=sceVrTracker2Finalize();
        if(rc){loft_stage("tracker-stop",rc);return;}
        H.tracker_on=H.hmd_registered=false;
    }
    if(loft_request){
        loft_request->tracker_ready=false;

    }
    if(H.loaded){
        const int rc=sceHmd2ReprojectionTerminate();
        if(rc){loft_stage("projection-stop",rc);return;}
        H.loaded=false;
    }
    if(H.opened){
        const int rc=sceHmd2Close(H.hmd);
        if(rc){loft_stage("headset-close",rc);return;}
        H.opened=false;
    }
    if(loft_modules.initialized){
        const int rc=sceHmd2Terminate();
        if(rc){loft_stage("headset-stop",rc);return;}
        loft_modules.initialized=0;
    }
    if(loft_request)loft_request->headset_open=false;
    gaze_started=false;retry_gaze=0;
    H.next_try=0;
    loft_request=NULL;
}
