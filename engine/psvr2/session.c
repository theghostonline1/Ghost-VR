/* SPDX-License-Identifier: GPL-3.0-or-later
 * Ghost VR's own PS VR2 session. The TV remains owned by the application.
 * No game, second title, separate camera owner or external surface. */
#include <stdatomic.h>
#include <pthread.h>
#include "focus.h"
#include "agc/loft_gpu.h"
#include "handoff.h"
#include "scanout.h"
#include "mode.h"
#define GW_HEADSET_LOG "/data/ghostvr/headset.log"
enum { GW_EYE=GW_EYE_SIZE,GW_STEREO=2*GW_EYE,GW_SLOTS=3 };
int sceKernelAllocateDirectMemory(int64_t start,int64_t end,size_t bytes,size_t alignment,int type,int64_t *offset);
int sceKernelMapDirectMemory(void **address,size_t bytes,int protection,int flags,int64_t offset,size_t alignment);
int sceKernelMunmap(void *base,size_t bytes);
int sceKernelReleaseDirectMemory(int64_t offset,size_t bytes);
size_t sceKernelGetDirectMemorySize(void);
int sceKernelUsleep(unsigned usec);

enum { P_IDLE,P_DISPLAY };
static struct {
    pthread_t thread;
    bool started,exit_hook;
    atomic_int quit,immersive,configured,automatic,display,leaving,exchange;
    char path[1024];
} app;

void gv_home_select(int automatic)
{
    atomic_store(&app.automatic,!!automatic);
    if(!automatic)atomic_store(&app.leaving,1);
    atomic_store(&app.configured,1);
}
static const char *gv_home_display(void){return gh_display_name(atomic_load(&app.display));}

static atomic_int gaze_enabled=1;
static int gpu_failure;
void gv_loft_tracking(int enabled){atomic_store(&gaze_enabled,!!enabled);}
static loft_layout layouts[3];
static const loft_map *loft;
/* Single producer (React), single consumer (headset). Never block the
 * renderer on a headset refresh. No eye buffer is in this exchange. */
enum { GW_DIRTY=4 };
/* 61 MB, so they are there only once the loft was started. */
typedef uint32_t gw_art[GV_ART_SIZE*GV_ART_SIZE],gw_ui[GH_WIDTH*GH_HEIGHT];
static gw_art *art_pixels;
static gw_ui *ui_pixels;
_Static_assert(GH_WIDTH==GV_LOFT_WIDTH && GH_HEIGHT==GV_LOFT_HEIGHT,"the app draws what the loft shows");
static struct {
    int back,front;
    atomic_int middle;
    atomic_uint generation;
    unsigned ticket[3];
    uint64_t serial[3],sequence,art_id[3],last_art;
    bool have_picture,dirty;
    uint64_t published;
    unsigned last_ticket;
} surface={.back=0,.front=1,.middle=2};

/* Only the consumer invalidates its view. An in-progress TV memcpy
 * finishes normally and carries its old ticket through the exchange. */
static void forget_picture(void)
{
    atomic_fetch_add(&surface.generation,1);
    surface.have_picture=false;
    atomic_store(&app.immersive,0);
}

int gv_home_wants_picture(void){return atomic_load(&app.exchange);}
int gv_home_immersive(void){return atomic_load(&app.immersive);}
void gv_home_publish(const uint32_t *pixels,int width,int height,int section,int header,int shortcuts,int shelves,int dirty,
                     const uint32_t *art,int art_width,int art_height,uint64_t artwork_id)
{
    const unsigned ticket=atomic_load(&surface.generation);
    if(!pixels || width!=GH_WIDTH || height!=GH_HEIGHT || !gv_home_wants_picture())return;
    const uint64_t now=psvr2_now_us();
    // A final paint inside the throttle window still has to reach the eyes.
    if(!art || art_width<=0 || art_height<=0)artwork_id=0;
    surface.dirty|=dirty!=0 || surface.last_art!=artwork_id;
    if(surface.last_ticket==ticket && surface.published && (!surface.dirty || now-surface.published<15000))return;
    surface.dirty=false;
    if(artwork_id && surface.art_id[surface.back]!=artwork_id)
        loft_crop(art_pixels[surface.back],art,art_width,art_height);
    surface.last_art=surface.art_id[surface.back]=artwork_id;
    memcpy(ui_pixels[surface.back],pixels,sizeof ui_pixels[0]);
    layouts[surface.back]=loft_panels(section,header,shortcuts,shelves);
    surface.ticket[surface.back]=ticket;
    surface.serial[surface.back]=++surface.sequence;
    surface.back=atomic_exchange(&surface.middle,surface.back|GW_DIRTY)&3;
    surface.published=now;
    surface.last_ticket=ticket;
}
static const uint32_t *home_picture(void)
{
    if(atomic_load(&surface.middle)&GW_DIRTY){
        surface.front=atomic_exchange(&surface.middle,surface.front)&3;
        surface.have_picture=surface.ticket[surface.front]==atomic_load(&surface.generation);
    }
    return surface.have_picture?ui_pixels[surface.front]:NULL;
}

/* The UI gets only hits on its own surface. A click keeps its own
 * coordinates until consumed. Never let a stale click cross a transition. */
static struct {
    pthread_mutex_t lock;
    uint64_t time;
    float u,v;
    bool press;
    int hand;
} pointer={.lock=PTHREAD_MUTEX_INITIALIZER};

static struct {
    uint64_t time;
    uint32_t buttons;
    uint8_t x,y;
} controls;

/* A single Sense reader in immersive mode. Let the native menu-hold
 * recognizer distinguish an Options tap from a recenter. Only trigger
 * pulls started off the panels can become category shortcuts. */
static void publish_controls(const psvr2_controller *c,const gh_home *home,uint64_t now)
{
    uint32_t buttons=0;
    float x=0,y=0,strength=0;
    bool connected=false;
    for(int i=0;c && i<2;i++){
        if(!c[i].connected || c[i].source!=1)continue;
        connected=true;
        if(home->hand[i].cycle)buttons|=i?0x200u:0x100u;
        buttons|=loft_buttons(i,c[i].buttons)&(VRM_PAD_L1|VRM_PAD_R1|VRM_PAD_CROSS|
                  VRM_PAD_CIRCLE|VRM_PAD_SQUARE|VRM_PAD_TRIANGLE);
        if(c[i].buttons&PSVR2_BTN_MENU)buttons|=0x8u;
        const float d=fmaxf(fabsf(c[i].stick[0]),fabsf(c[i].stick[1]));
        if(d>strength && d<=1.f){
            strength=d;x=c[i].stick[0];y=c[i].stick[1];
        }
    }
    pthread_mutex_lock(&pointer.lock);
    controls.time=connected?now:0;
    controls.buttons=buttons;
    controls.x=(uint8_t)gr_round(128+127*x);
    controls.y=(uint8_t)gr_round(128-127*y);
    pthread_mutex_unlock(&pointer.lock);
}
int gv_home_controls(uint32_t *buttons,uint8_t *x,uint8_t *y)
{
    pthread_mutex_lock(&pointer.lock);
    int valid=controls.time && psvr2_now_us()-controls.time<=100000;
    if(valid){*buttons=controls.buttons;*x=controls.x;*y=controls.y;}
    pthread_mutex_unlock(&pointer.lock);
    return valid;
}

static void publish_pointer(const gh_home *home,uint64_t now)
{
    const gh_pointer *hit=home?&home->hand[home->primary]:NULL;
    pthread_mutex_lock(&pointer.lock);
    if(!hit || !hit->hit){
        pointer.time=0;pointer.press=false;
    }else if(!pointer.press || now-pointer.time>100000){
        pointer.time=now;pointer.u=hit->u;pointer.v=hit->v;
        pointer.hand=home->primary;pointer.press=hit->press;
    }
    pthread_mutex_unlock(&pointer.lock);
}
int gv_home_pointer(float *u,float *v,int *hand,int *press)
{
    if(!gv_home_immersive())return 0;
    pthread_mutex_lock(&pointer.lock);
    int valid=pointer.time && psvr2_now_us()-pointer.time<=100000;
    if(valid){
        *u=pointer.u;*v=pointer.v;*hand=pointer.hand;*press=pointer.press;
    }
    pointer.press=false;
    pthread_mutex_unlock(&pointer.lock);
    return valid;
}

typedef struct {
    void *base,*images[GW_SLOTS];
    uint64_t draw_sum,draw_peak,draw_count,draw_over,draw_first,draw_last;
    int64_t offset;
    size_t bytes;
    uint64_t frame,started,last_note,placed,submitted,tracked[2],connected[2],late;
    unsigned centers;
    int workers;
    loft_gpu *gpu;
    int gpu_rc;
    uint64_t gaze_frames,fixed_frames,full_frames,attempts;
    uint64_t rendered_pixels,gaze_draw_us,fixed_draw_us,mirror_frames,art_frames;
    bool timed_out;
    float fov[2][4];
    unsigned errors;
    bool active;
    struct gw_pool *pool;
    gw_density density[2];
    bool warped;
    gh_home home;

    gh_presentation presentation;
    enum gh_display state;
    bool stereo,failed;
    bool has_image[GW_SLOTS];
    uint64_t last_valid;
    unsigned head_changes,eye_changes,view_changes,missing_poses;
    psvr2_pose latest_head,latest_eyes[2];
    gw_pos last_view;
    bool have_view;
} gw_output;
static gv_handoff display_tick(gw_output *out,gw_video *v,bool *visible)
{
    *visible=gv_loft_visible(v)!=0;
    if(*visible)v->status_valid=true;
    const int worn=v->wear_valid?(int)v->worn:-1;
    const uint64_t now=psvr2_now_us();
    const gv_handoff owner=gv_presenter_tick(now,worn,out->active,out->stereo,v->system_screen,
                                             atomic_load(&app.automatic)!=0);
    out->stereo=false;
    gh_observe_mode(&out->home,now,v,false);

    if(!*visible || owner.stop){
        publish_pointer(NULL,0);
        publish_controls(NULL,NULL,0);
    }
    return owner;
}


static bool sample_view(gw_output *out,uint64_t display,bool visible,psvr2_pose *head,psvr2_pose eyes[2])
{
    const uint64_t now=psvr2_now_us();
    const bool sampled=psvr2_head(display,head,eyes,NULL,NULL) && gw_pose_ok(head) &&
                       gw_pose_ok(eyes) && gw_pose_ok(eyes+1);
    if(!sampled)out->missing_poses++;
    if(sampled && visible){
        if(out->last_valid){
            if(memcmp(&out->latest_head,head,sizeof *head))out->head_changes++;
            if(memcmp(out->latest_eyes,eyes,sizeof out->latest_eyes))out->eye_changes++;
        }
        out->latest_head=*head;
        memcpy(out->latest_eyes,eyes,sizeof out->latest_eyes);
        out->last_valid=now;
        return true;
    }
    if(!sampled)
        *head=out->last_valid?out->latest_head:(psvr2_pose){.quat={0,0,0,1}};
    return false;
}
static void headset_report(const gw_output *out,const gw_video *v,const char *state)
{
#ifdef GW_HEADSET_LOG
    FILE *f=fopen(GW_HEADSET_LOG,"w");
    if(!f)return;
    fprintf(f,"eye_pixels=%d\nlibrary_width=%d\ndensity=%d\n",GW_EYE,GH_WIDTH,out->warped);
    fprintf(f,"face_pixels=%d\ndepth_samples=%d\nworkers=%d\ndraw_mean_us=%llu\ndraw_peak_us=%llu\ndraw_over_16667=%llu\ndraws=%llu\ndraw_interval_us=%llu\n",
            LOFT_SIDE,LOFT_DEPTH,out->workers,
            (unsigned long long)(out->draw_count?out->draw_sum/out->draw_count:0),
            (unsigned long long)out->draw_peak,(unsigned long long)out->draw_over,
            (unsigned long long)out->draw_count,(unsigned long long)(out->draw_last-out->draw_first));
    fprintf(f,"renderer=%s\ngpu_rc=%d\ngaze_enabled=%d\ngaze_frames=%llu\nfixed_frames=%llu\nfull_frames=%llu\nmean_pixels_per_pair=%llu\n",
            out->gpu?"agc":"software",out->gpu_rc,atomic_load(&gaze_enabled),
            (unsigned long long)out->gaze_frames,(unsigned long long)out->fixed_frames,
            (unsigned long long)out->full_frames,
            (unsigned long long)(out->attempts?out->rendered_pixels/out->attempts:0));
    fprintf(f,"gaze_rc=%d\ngaze_mean_us=%llu\nfixed_mean_us=%llu\n",
            gv_loft_gaze_status(),
            (unsigned long long)(out->gaze_frames?out->gaze_draw_us/out->gaze_frames:0),
            (unsigned long long)(out->fixed_frames?out->fixed_draw_us/out->fixed_frames:0));
    fprintf(f,"mirror_rc=%d\nmirror_frames=%llu\nwindow_frames=%llu\n",gv_loft_mirror_status(),
            (unsigned long long)out->mirror_frames,(unsigned long long)out->art_frames);
    fprintf(f,"library_late=%llu\n",(unsigned long long)out->late);
    const gh_presentation *p=&out->presentation;
    fprintf(f,"owner=%s\nui_overlay=%d\nvr_screen=%d\noutside=%d\ndevice_status=%u\n"
              "flip_rc=0x%08x\nflip_samples=%u\nflip_errors=%u\nflips=%llu\ncompleted=%llu\n"
              "head_changes=%u\neye_changes=%u\nview_changes=%u\nmissing_poses=%u\n"
              "disable_rc=0x%08x\nunbind_rc=0x%08x\nport_rc=0x%08x\n",
            gv_home_display(),v->ui_overlay,v->vr_screen,v->outside,v->device_status,
            (unsigned)p->flip_rc,p->polls,p->failures,(unsigned long long)p->flips,(unsigned long long)p->marker,
            out->head_changes,out->eye_changes,out->view_changes,out->missing_poses,
            (unsigned)v->disable_rc,(unsigned)v->unbind_rc,(unsigned)v->port_rc);
    fprintf(f,"state=%s\nstage=%s\nrc=0x%08x\nheadset=%d\ntracker=%d\noutput=%d\n"
              "worn=%d\nsystem_screen=%d\nsubmitted=%llu\nlibrary=%llu\nleft_tracked=%llu\nright_tracked=%llu\n"
              "left_connected=%llu\nright_connected=%llu\ncenters=%u\n",
        state,v->stage?v->stage:"none",(unsigned)v->rc,v->headset_open,v->tracker_ready,v->output_ready,
        v->worn,v->system_screen,(unsigned long long)out->submitted,
        (unsigned long long)out->placed,(unsigned long long)out->tracked[0],(unsigned long long)out->tracked[1],
        (unsigned long long)out->connected[0],(unsigned long long)out->connected[1],out->centers);
    fprintf(f,"left_register=0x%08x\nright_register=0x%08x\nleft_pose=0x%08x\nright_pose=0x%08x\n",
            (unsigned)v->register_rc[0],(unsigned)v->register_rc[1],
            (unsigned)v->controller_rc[0],(unsigned)v->controller_rc[1]);
    fclose(f);
    if(out->draw_count && strcmp(state,"tv")==0)rename(GW_HEADSET_LOG,"/data/ghostvr/loft-last.log");
#else
    (void)out;(void)v;(void)state;
#endif
}
static bool start_worker(pthread_t *thread,void *(*entry)(void *),void *arg)
{
    pthread_attr_t a;
    if(pthread_attr_init(&a))return false;
    bool ok=!pthread_attr_setstacksize(&a,2*1024*1024) && !pthread_create(thread,&a,entry,arg);
    pthread_attr_destroy(&a);
    return ok;
}

enum { GW_THREADS=6, GW_JOBS=16, GW_BANDS=GW_JOBS/2 };
typedef struct {
    gw_view view;
    const gh_home *home;
    const uint32_t *picture;
} gw_band;
struct gw_pool {
    pthread_mutex_t lock;
    pthread_cond_t cv,done;
    pthread_t workers[GW_THREADS-1];
    gw_band jobs[GW_JOBS];
    int running,remaining,next;
    bool stop;
};
static void draw_band(gw_band *task)
{
    // Compose into a cache-sized strip, then stream it once to the registered
    // display image. Never read scanout or allocate a fourth 128 MiB pair.
    enum { ROWS=16 };
    _Alignas(64) uint32_t stripe[GW_EYE*ROWS];
    const gw_view *dest=&task->view;
    gw_view view=*dest;
    const int first=view.density?view.density->first[0]:0;
    const int end=view.density?view.density->end[0]:view.width;
    view.pixels=stripe;
    view.pitch=GW_EYE;
    if(!task->picture)memset(stripe,0,sizeof stripe);
    for(int y=dest->from;y<dest->to;y+=ROWS){
        view.first_row=view.from=y;
        view.to=y+ROWS<dest->to?y+ROWS:dest->to;
        if(task->picture)loft_draw(&view,loft,&layouts[surface.front],task->home,task->picture);
        for(int j=y;j<view.to;j++)
            gv_stream_line(gw_row(dest,j)+first,gw_row(&view,j)+first,end-first);
    }
    gv_stream_finish();
}
/* Lock held at entry and return. A band has a unique writer, even
 * when fewer threads than requested were available. */
static void drain_jobs(struct gw_pool *p)
{
    while(p->next){
        gw_band *task=&p->jobs[--p->next];
        pthread_mutex_unlock(&p->lock);
        draw_band(task);
        pthread_mutex_lock(&p->lock);
        if(!--p->remaining)pthread_cond_signal(&p->done);
    }
}
static void *sample_thread(void *arg)
{
    struct gw_pool *p=arg;
    pthread_mutex_lock(&p->lock);
    for(;;){
        while(!p->next && !p->stop)pthread_cond_wait(&p->cv,&p->lock);
        if(p->stop)break;
        drain_jobs(p);
    }
    pthread_mutex_unlock(&p->lock);
    return NULL;
}
static void start_pool(struct gw_pool *p)
{
    pthread_mutex_init(&p->lock,NULL);
    pthread_cond_init(&p->cv,NULL);pthread_cond_init(&p->done,NULL);
    while(p->running<GW_THREADS-1 && start_worker(&p->workers[p->running],sample_thread,p))p->running++;
}
static void stop_pool(struct gw_pool *p)
{
    pthread_mutex_lock(&p->lock);
    p->stop=true;
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->lock);
    for(int i=0;i<p->running;i++)pthread_join(p->workers[i],NULL);
    pthread_cond_destroy(&p->done);pthread_cond_destroy(&p->cv);
    pthread_mutex_destroy(&p->lock);
}
static void run_bands(struct gw_pool *p,int count)
{
    if(p->running){
        pthread_mutex_lock(&p->lock);
        p->remaining=p->next=count;
        pthread_cond_broadcast(&p->cv);
        drain_jobs(p);
        while(p->remaining)pthread_cond_wait(&p->done,&p->lock);
        pthread_mutex_unlock(&p->lock);
    }else for(int i=0;i<count;i++)draw_band(&p->jobs[i]);
}
/* Jobs pop from the end. Schedule centre bands first and give each
 * band a share of the pixels actually sampled by the headset. */
static void band_rows(gw_view *v,int index)
{
    const int part=GW_BANDS-1-index/2;
    const int band=(part&1)?GW_BANDS/2+part/2:GW_BANDS/2-1-part/2;
    const int y=v->density?v->density->first[1]:0;
    const int h=v->density?v->density->end[1]-y:v->height;
    v->from=y+band*h/GW_BANDS;
    v->to=y+(band+1)*h/GW_BANDS;
}
static void draw_stereo(struct gw_pool *p,const gw_view views[2],const gh_home *home,const uint32_t *picture)
{
    for(int i=0;i<GW_JOBS;i++){
        const int e=i%2;
        gw_band *b=&p->jobs[i];
        *b=(gw_band){.view=views[e],.home=home,.picture=picture};
        band_rows(&b->view,i);
    }
    run_bands(p,GW_JOBS);
}

static gw_view output_view(const gw_output *out,uint32_t *buffer,int side,psvr2_pose eye)
{
    gw_view v=gw_view_of(buffer+GW_EYE*side,GW_EYE,GW_EYE,GW_STEREO,out->fov[side],eye);
    if(out->warped)v.density=&out->density[side];
    return v;
}
static int submit_black(gw_output *out,int index,uint64_t frame,uint64_t display,
                        const psvr2_pose *head)
{
    if(out->has_image[index]){
        if(out->gpu){
            int rc=loft_gpu_draw(out->gpu,index,NULL,NULL,NULL,NULL,0);
            if(rc){
                out->gpu_rc=rc;
                out->timed_out=rc==LOFT_GPU_TIMEOUT;
                gpu_failure=out->gpu_rc;
                out->failed=true;
                return rc;
            }
        }else{
            const psvr2_pose eye={.quat={0,0,0,1}};
            gw_view views[2]={output_view(out,out->images[index],0,eye),output_view(out,out->images[index],1,eye)};
            draw_stereo(out->pool,views,NULL,NULL);
        }
        out->has_image[index]=false;
    }
    return psvr2_submit(index,frame,display,head,out->fov[0],out->fov[1]);
}
static void close_output(gw_output *out,gw_video *v)
{
    atomic_store(&app.display,GH_RETURNING);
    atomic_store(&app.exchange,0);
    forget_picture();
    publish_pointer(NULL,0);
    publish_controls(NULL,NULL,0);
    if(out->pool){stop_pool(out->pool);free(out->pool);out->pool=NULL;}
    if(out->active)headset_report(out,v,"leaving");
    if(out->active || v->disable_rc || v->port_rc)psvr2_output_stop();
    out->active=false;
    v->output_ready=false;
    gv_presenter_stopped();
    if(v->disable_rc || v->port_rc){
        out->failed=true;
        atomic_store(&app.automatic,0);
        atomic_store(&app.display,GH_NO_OUTPUT);
        headset_report(out,v,"detach-failed");
        return;
    }
    if(out->timed_out){
        // Never free a target, descriptor or texture an unretired DCB may read.
        headset_report(out,v,"gpu-timeout");
        atomic_store(&app.automatic,0);
        atomic_store(&app.display,GH_NO_OUTPUT);
        return;
    }
    if(out->base){
        loft=NULL;
        sceKernelMunmap(out->base,out->bytes);
        sceKernelReleaseDirectMemory(out->offset,out->bytes);
        out->base=NULL;
    }
    const uint64_t frame=out->frame;
    atomic_store(&app.display,atomic_load(&app.automatic)?GH_IDLE:GH_TV);
    headset_report(out,v,"tv");
    *out=(gw_output){.frame=frame};
}

static int open_output(gw_output *out,gw_video *v)
{
    if(!atomic_load(&app.automatic) || out->base)return P_DISPLAY;
    atomic_store(&app.display,GH_ENTERING);
    headset_report(out,v,"starting");
    int rc=gv_loft_open_device(v);
    if(rc!=GW_READY)return P_DISPLAY;
    psvr2_info info={0};
    psvr2_get_info(&info);
    gw_status(v,"headset-fov",0);
    /* Both the rendered rays and HMD2 use Ghostlight's overscan margin. */
    for(int i=0;i<4;i++){
        if(!(info.fov[i]>.01f && info.fov[i]<10))return P_DISPLAY;
        info.fov[i]*=1.15f;
    }
    for(int i=0;i<4;i++){
        out->fov[0][i]=info.fov[i];
        out->fov[1][i]=info.fov[i<2 ? 1-i : i];
    }
    const size_t one=(size_t)GW_EYE*GW_STEREO*4;
    // Keep the room in the same direct allocation as scanout, away from the React heap.
    const size_t aligned_map=(sizeof(loft_map)+65535)&~(size_t)65535;
    const size_t boundary=2u*1024*1024; // AGC tiled surface alignment
    out->bytes=GW_SLOTS*one+aligned_map+loft_gpu_bytes();
    rc=sceKernelAllocateDirectMemory(0,(int64_t)sceKernelGetDirectMemorySize(),out->bytes,boundary,12,&out->offset);
    if(gw_status(v,"vr-memory",rc))return P_DISPLAY;
    rc=sceKernelMapDirectMemory(&out->base,out->bytes,0x33,0,out->offset,boundary);
    if(gw_status(v,"vr-map",rc)){
        out->base=NULL;
        sceKernelReleaseDirectMemory(out->offset,out->bytes);
        return P_DISPLAY;
    }
    loft_map *map=(loft_map *)((uint8_t*)out->base+GW_SLOTS*one);
    FILE *asset=fopen(app.path,"rb");
    const bool loaded=loft_read(asset,map);
    if(asset)fclose(asset);
    if(!loaded){gw_status(v,"loft-asset",-1);return P_DISPLAY;}
    loft=map;
    memset(out->base,0,one*GW_SLOTS);
    for(int i=0;i<GW_SLOTS;i++)out->images[i]=(uint8_t*)out->base+i*one;

    out->gpu_rc=gpu_failure;
    if(!gpu_failure){
        gw_status(v,"agc-start",0);
        gv_flush_display(out->base,one*GW_SLOTS);
        out->gpu=(loft_gpu *)((uint8_t*)map+aligned_map);
        out->gpu_rc=loft_gpu_start(out->gpu,map,out->images);
        if(out->gpu_rc){
            gpu_failure=out->gpu_rc;
            out->timed_out=out->gpu_rc==LOFT_GPU_TIMEOUT;
            if(out->timed_out)return P_DISPLAY;
            out->gpu=NULL;
        }
    }
    for(int i=0;i<2;i++)gw_density_init(out->density+i);
    if(!atomic_load(&app.automatic) || atomic_load(&app.quit))return P_IDLE;
    gw_status(v,"vr-start",0);
    if(gv_loft_output_start(GW_EYE,GW_EYE,out->images,GW_SLOTS,PSVR2_MODE_120_HALF,out->gpu!=NULL)){
        if(!out->gpu || v->disable_rc || v->port_rc || v->unbind_rc)return P_DISPLAY;
        out->gpu_rc=-16;
        out->gpu=NULL;
        gpu_failure=out->gpu_rc;
        if(gv_loft_output_start(GW_EYE,GW_EYE,out->images,GW_SLOTS,PSVR2_MODE_120_HALF,false))return P_DISPLAY;
    }
    // From here even allocation failure must detach before freeing scanout.
    v->output_ready=out->active=true;
    if(!out->gpu){
        gw_status(v,"vr-worker",0);
        out->pool=calloc(1,sizeof *out->pool);
        if(!out->pool)return P_DISPLAY;
        start_pool(out->pool);
        out->workers=out->pool->running+1;
    }
    out->warped=!v->linear_output;
    out->started=psvr2_now_us();
    gv_presenter_started(out->started,true);
    /* Enable the private UI exchange. The TV keeps ownership until the
     * Director sees the first accepted, placed stereo pair. */
    atomic_store(&app.exchange,1);
    gw_status(v,"vr-ready",0);
    headset_report(out,v,"entering");
    return P_IDLE;
}
static int start_if_worn(gw_output *out,gw_video *v,int worn)
{
    const uint64_t now=psvr2_now_us();
    if(!gv_presenter_tick(now,worn,false,false,false,atomic_load(&app.automatic)!=0).start)
        return P_IDLE;
    int result=open_output(out,v);
    if(result!=P_IDLE || !out->active){
        headset_report(out,v,"failed");
        close_output(out,v);
        gv_presenter_started(now,false);
    }
    return result;
}
static int place_density(gw_output *out,int slot,const gw_view views[2],
                          const psvr2_pose *head,const psvr2_pose eyes[2],uint64_t now)
{
    out->attempts++;
    if(!out->warped){
        out->rendered_pixels+=2ULL*GW_EYE*GW_EYE;
        return VR_DENSITY_OFF;
    }
    float focus[2][2];
    bool enabled=atomic_load(&gaze_enabled)!=0;
    bool tracked=enabled && gv_loft_gaze(now,head,eyes,out->fov,focus);
    if(!enabled)gv_loft_end_gaze();
    for(int e=0;e<2;e++){
        const float centre[2]={.5f,.5f};
        vr_density_eye plan;
        vr_density_plan(GW_EYE,GW_EYE,tracked?focus[e]:centre,&plan);
        // Keep the text at 1:1 across its entire footprint on the GPU.
        // On CPU keep the previous pixel budget if the GPU is unavailable.
        if(out->gpu)loft_cover_text(&plan,views+e,&layouts[surface.front]);
        gw_density_apply(&out->density[e],plan,!out->gpu);
        gv_loft_write_density(slot,e,&plan);
        out->rendered_pixels+=(uint64_t)vr_density_used(plan.x)*vr_density_used(plan.y);
    }
    return tracked?VR_DENSITY_GAZE:VR_DENSITY_FIXED;
}

static bool library_frame(gw_output *out,gw_video *v)
{

    gh_home *home=&out->home;
    bool present=false;

    const gv_handoff owner=display_tick(out,v,&present);
    if(owner.stop)return false;

    const uint64_t frame=out->frame+1;
    uint64_t display=0;
    int rc=psvr2_begin_frame(frame,&display);
    if(rc){
        publish_controls(NULL,NULL,0);publish_pointer(NULL,0);gh_suspend_input(home);
        atomic_store(&app.immersive,0);
        gv_loft_mirror(false);
        gw_status(v,"begin-frame",rc);
        if(!out->errors)headset_report(out,v,"begin-failed");
        sceKernelUsleep(1500);
        if(++out->errors>=60){out->failed=true;return false;}
        return true;
    }
    out->frame=frame;
    const uint64_t now=psvr2_now_us();
    psvr2_pose head={.quat={0,0,0,1}},eyes[2]={0};
    const bool tracked=sample_view(out,display,present,&head,eyes);
    if(!tracked){gh_suspend_input(home);gv_loft_end_gaze();}
    psvr2_controller c[2]={0};
    bool requested=false;
    if(tracked){
        psvr2_poll();
        for(int i=0;i<2;i++){
            psvr2_get_controller(i,display,c+i);
            gh_resume_buttons(home->held+i,c+i);
            if(c[i].source==1 && c[i].connected)out->connected[i]++;
            if(c[i].source==1 && c[i].tracked)out->tracked[i]++;
        }
        const bool r3=(c[1].buttons&PSVR2_BTN_STICK)!=0;
        requested=psvr2_take_recenter() || (r3 && !home->center.manual_down);
        home->center.manual_down=r3;
    }
    /* Ghostlight app_vr_recenter accepts a real R3 after warm-up,
     * even if automatic placement is still waiting for a steady head. */
    const bool manual=requested && now>=out->started && now-out->started>=VR_WEAR_OUTPUT_US;
    const bool centered=gh_center_frame(home,now,display,tracked?&head:NULL,eyes,manual);
    if(centered){
        out->centers++;
        out->have_view=false;
    }
    const uint32_t *picture=tracked && home->placed?home_picture():NULL;
    const int idx=(int)(frame%GW_SLOTS);
    uint32_t *buffer=out->images[idx];
    if(picture){
        home->artwork_id=surface.art_id[surface.front];
        home->window=home->artwork_id?art_pixels[surface.front]:NULL;
        if(home->window)out->art_frames++;
        home->seconds=(float)((now-out->started)*.000001);
        loft_point(home,&layouts[surface.front],c,now);
        gw_view views[2]={output_view(out,buffer,0,gh_local_eye(&home->center,eyes[0])),
                          output_view(out,buffer,1,gh_local_eye(&home->center,eyes[1]))};
        const gw_pos position=gw_eye(views,gw_at(0,-.10f,-GH_AWAY));
        if(out->have_view && gw_length(gw_minus(position,out->last_view))>.0001f)out->view_changes++;
        out->last_view=position;
        out->have_view=true;
        uint64_t begin=psvr2_now_us();
        const int density_mode=place_density(out,idx,views,&head,eyes,now);
        if(out->gpu){
            int draw_rc=loft_gpu_draw(out->gpu,idx,views,home,&layouts[surface.front],picture,surface.serial[surface.front]);
            if(draw_rc){
                out->gpu_rc=draw_rc;
                out->timed_out=draw_rc==LOFT_GPU_TIMEOUT;
                gpu_failure=out->gpu_rc;
                out->failed=true;
                gw_status(v,"agc-draw",draw_rc);
                return false;
            }
        }else draw_stereo(out->pool,views,home,picture);
        out->has_image[idx]=true; // Even if a late system screen requires blanking this slot.
        const uint64_t elapsed=psvr2_now_us()-begin;
        if(!out->draw_count)out->draw_first=begin;
        out->draw_last=begin+elapsed;
        out->draw_count++;
        out->draw_sum+=elapsed;
        if(density_mode==VR_DENSITY_GAZE){
            out->gaze_frames++;
            out->gaze_draw_us+=elapsed;
        }else if(density_mode==VR_DENSITY_FIXED){
            out->fixed_frames++;
            out->fixed_draw_us+=elapsed;
        }else out->full_frames++;
        if(elapsed>out->draw_peak)out->draw_peak=elapsed;
        if(elapsed>16667)out->draw_over++;
        if(!gv_loft_visible(v) || atomic_load(&app.quit) ||
           !atomic_load(&app.automatic))picture=NULL;
    }
    if(!picture){
        gv_loft_mirror(false);
        if(!tracked || home->placed)gh_suspend_input(home);
        atomic_store(&app.immersive,0);
        publish_pointer(NULL,0);
        publish_controls(NULL,NULL,0);
    }
    rc=picture?psvr2_submit(idx,frame,display,&head,out->fov[0],out->fov[1])
              :submit_black(out,idx,frame,display,&head);
    if(rc){
        gv_loft_mirror(false);
        gw_status(v,"vr-submit",rc);
        if(out->failed)return false;
        atomic_store(&app.immersive,0);
        gh_suspend_input(home);
        publish_pointer(NULL,0);
        publish_controls(NULL,NULL,0);
        if(!out->errors)headset_report(out,v,"submit-failed");
        if(++out->errors>=60){out->failed=true;return false;}
        return true;
    }
    const uint64_t done=psvr2_now_us();
    gh_output(home,done,display,present && v->worn && !v->system_screen);
    out->errors=0;
    out->submitted++;
    gh_presentation *progress=&out->presentation;
    gh_image(progress,done,frame,picture!=NULL);
    if(v->flip_status && (!progress->polled || done-progress->polled>=100000)){
        uint64_t count=0,marker=0;
        const int result=v->flip_status(&count,&marker);
        gh_flipped(progress,done,frame,result,count,marker);
    }
    /* Ghostlight app_vr_take_placed_pair: submit succeeded, the front
     * is placed and the app drew this frame. Statistics never own input. */
    out->stereo=picture!=NULL;
    const bool entered=out->stereo && owner.headset;
    if(picture){
        out->placed++;
        if(display && done>display)out->late++;
        gw_status(v,entered?"library":"first-pair",0);
    }else if(present)gw_status(v,!tracked?"headset-pose":!home->placed?"centering":"waiting-ui",0);
    if(entered){
        publish_pointer(home,done);
        publish_controls(c,home,done);
    }else{
        publish_pointer(NULL,0);
        publish_controls(NULL,NULL,0);
    }
    const enum gh_display state=!v->worn?GH_RETURNING:v->outside?GH_BOUNDARY:
        v->system_screen?GH_SYSTEM:entered?GH_LIBRARY:picture?GH_ENTERING:GH_LOCATING;
    const bool changed=state!=out->state;
    out->state=state;
    atomic_store(&app.display,state);
    // Never mirror a placement frame. SetParam and SubmitFlip have both
    // succeeded here and the presenter owns a placed picture.
    if(entered && gv_loft_mirror(true))out->mirror_frames++;
    atomic_store(&app.immersive,entered);
    if(!out->last_note || changed || centered || now-out->last_note>=2000000){
        headset_report(out,v,gh_display_name(state));
        out->last_note=now;
    }
    return true;
}

static void *loft_thread(void *data)
{
    gw_video *v=data;
    gw_output out={0};
    int last_wear=-2,last_rc=0;
    gv_presenter_reset();
    while(!atomic_load(&app.quit)){
        if(!atomic_load(&app.configured)){sceKernelUsleep(20000);continue;}
        if(atomic_exchange(&app.leaving,0) || !atomic_load(&app.automatic)){
            const gv_handoff change=gv_presenter_tick(psvr2_now_us(),-1,out.active,false,false,false);
            if(change.stop)close_output(&out,v);
            if(atomic_load(&app.display)!=GH_NO_OUTPUT && !atomic_load(&app.automatic))
                atomic_store(&app.display,GH_TV);
            last_wear=-2;
            sceKernelUsleep(50000);
            continue;
        }
        if(out.active){
            if(library_frame(&out,v))continue;
            const bool failed=out.failed;
            if(failed)headset_report(&out,v,"failed");
            close_output(&out,v);
            if(failed)gv_presenter_started(psvr2_now_us(),false);
            last_wear=-2;
            continue;
        }
        const int worn=gv_loft_watch(v);
        atomic_store(&app.display,GH_IDLE);
        if(worn!=last_wear || last_rc!=v->rc){
            headset_report(&out,v,worn<0?"unavailable":worn?"wear":"tv");
            last_wear=worn;last_rc=v->rc;
        }
        if(start_if_worn(&out,v,worn)!=P_IDLE)last_wear=-2;
        if(out.active)continue;
        sceKernelUsleep(100000);
    }
    if(out.active)close_output(&out,v);
    headset_report(&out,v,"closing");
    psvr2_shutdown();
    atomic_store(&app.display,GH_TV);
    headset_report(&out,v,v->headset_open?"shutdown-failed":"closed");
    free(v);
    return NULL;
}

/* Called by the render thread before the native host tears down its
 * runtime. The system can terminate a title without running CRT atexit. */
void gv_home_shutdown(void)
{
    if(!app.started)return;
    atomic_store(&app.quit,1);
    pthread_join(app.thread,NULL);
    app.started=false;
    free(ui_pixels);free(art_pixels);
    ui_pixels=NULL;art_pixels=NULL;
}
int gv_home_start(const char *path)
{
    if(app.started)return 0;
    if(!app.exit_hook){
        if(atexit(gv_home_shutdown))return -1;
        app.exit_hook=true;
    }
    if(!path || !*path || strlen(path)>=sizeof app.path)return -1;
    strcpy(app.path,path);
    gw_video *s=calloc(1,sizeof *s);
    art_pixels=calloc(3,sizeof *art_pixels);
    ui_pixels=calloc(3,sizeof *ui_pixels);
    atomic_store(&app.quit,0);
    if(!s || !art_pixels || !ui_pixels || !start_worker(&app.thread,loft_thread,s)){
        free(s);free(ui_pixels);free(art_pixels);
        ui_pixels=NULL;art_pixels=NULL;
        return -1;
    }
    app.started=true;
    return 0;
}
