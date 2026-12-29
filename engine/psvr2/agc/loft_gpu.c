/* SPDX-License-Identifier: GPL-3.0-or-later
 * Native stereo pass. PS5 React has already initialized AGC for the TV.
 * All storage referenced by the command buffer is GPU-visible direct memory.
 * A synchronous EOP fence retires both views before HMD2 gets their target. */
#include "loft_gpu.h"
#include "eng_agc_writer.h"
#include "eng_agc_shader_header.h"
#include "../../shaders/agc/loft_pipe.h"
#include "pipeline.h"
#include "../scanout.h"

int sceKernelUsleep(unsigned usec);
typedef struct {
    float basis[3][4],eye[4],tan[4],band[4],frame[4],map[4];
    float planes[4][4],beams[2][4],hands[2][4];
} loft_uniforms;
_Static_assert(sizeof(loft_uniforms)==256,"loft.pipe uniform ABI");
_Static_assert(GW_EYE_SIZE==4096 && GH_WIDTH==2880 && GH_HEIGHT==1620 &&
               GV_ART_SIZE==640 && LOFT_SIDE==2560 && LOFT_DEPTH==256,
               "refresh the loft shader when its texture layout changes");
_Static_assert(offsetof(loft_map,visibility)==sizeof(((loft_map*)0)->depth),"depth atlas");
_Static_assert(offsetof(loft_map,colour)%256==0,"room alignment");

struct loft_gpu {
    _Alignas(16384) uint8_t shaders[65536];
    eng_agc_pipeline_t pipe;
    SceAgcRegister cx[128],sh[12],uc[3],state[4],blend[2],target[3][16];
    _Alignas(256) uint16_t quad[6];
    _Alignas(256) uint32_t textures[4][12];
    _Alignas(256) uint32_t commands[16384];
    _Alignas(64) volatile uint32_t fence;
    _Alignas(64) uint32_t marker;
    uint64_t serial,art_id;
    SceAgcRegister viewport[2][12],scissor[2][2];
    _Alignas(256) loft_uniforms constants[2];
    _Alignas(64) uint32_t descriptors[2][4];
    _Alignas(256) uint32_t ui[GH_HEIGHT][GH_WIDTH];
    _Alignas(256) uint32_t window[GV_ART_SIZE][GV_ART_SIZE];
};
size_t loft_gpu_bytes(void){return (sizeof(loft_gpu)+65535)&~(size_t)65535;}
int loft_gpu_target(uint32_t out[8],const void *address)
{
    return eng_agc_build_tsharp_render_target(out,(uintptr_t)address,2*GW_EYE_SIZE,GW_EYE_SIZE,0);
}

static void fill_eye(loft_uniforms *u,const gw_view *v,const gh_home *h,const loft_layout *layout)
{
    memset(u,0,sizeof *u);
    u->frame[3]=GW_EYE_SIZE;
    if(!v || !h)return;
    for(int i=0;i<3;i++){
        const gw_pos basis=gw_qturn(v->eye.quat,gw_at(i==0,i==1,i==2?-1:0));
        u->basis[i][0]=basis.x;u->basis[i][1]=basis.y;u->basis[i][2]=basis.z;
    }
    memcpy(u->eye,v->eye.pos,3*sizeof(float));
    u->tan[0]=v->cx/v->fx;u->tan[1]=(v->width-v->cx)/v->fx;
    u->tan[2]=v->cy/v->fy;u->tan[3]=(v->height-v->cy)/v->fy;
    for(int k=0;k<2;k++){
        u->band[k]=v->density?v->density->band[k].lo:0;
        u->band[k+2]=v->density?v->density->band[k].hi:GW_EYE_SIZE;
    }
    u->frame[0]=h->seconds;
    u->frame[1]=h->window?1:0;
    u->frame[2]=1;
    u->map[0]=GH_W;u->map[1]=GH_AWAY;u->map[2]=GH_H;u->map[3]=layout->split;
    for(int i=0;i<layout->count;i++){
        const loft_plane p=layout->plane[i];
        u->planes[i][0]=p.top;u->planes[i][1]=p.bottom;
        u->planes[i][2]=p.distance;u->planes[i][3]=p.offset;
    }
    for(int i=0;i<2;i++){
        const gh_pointer *ptr=h->hand+i;
        if(!ptr->tracked)continue;
        gw_pos tip=gw_eye(v,ptr->end),start=gw_eye(v,ptr->ray.o);
        if(tip.z>=-.05f)continue;
        if(start.z>-.05f)start=gw_plus(start,gw_scale(gw_minus(tip,start),(-.05f-start.z)/(tip.z-start.z)));
        gw_xy a=gw_linear_pixel(v,start),b=gw_linear_pixel(v,tip);
        u->beams[i][0]=a.x;u->beams[i][1]=a.y;u->beams[i][2]=b.x;u->beams[i][3]=b.y;
        u->hands[i][0]=1;u->hands[i][1]=ptr->hit;u->hands[i][2]=h->primary==i;u->hands[i][3]=ptr->down;
    }
}

static int submit(loft_gpu *g,int slot,const gw_view *views,const gh_home *h,const loft_layout *layout,bool probe)
{
    const eng_agc_pipeline_t *p=&g->pipe;
    const eng_agc_user_data_layout_t ud=p->user_data;
    SceAgcCommandBuffer cb;
    eng_agc_writer_reset_out_of_space_count();
    eng_agc_writer_init(&cb,g->commands,sizeof g->commands/4);
    if(eng_agc_writer_set_target(&cb,g->target[slot],16) ||
       eng_agc_writer_set_cx_indirect(&cb,p->cx_regs,p->cx_reg_count) ||
       eng_agc_writer_set_sh_indirect(&cb,p->sh_regs,p->sh_reg_count) ||
       eng_agc_writer_set_uc_indirect(&cb,p->uc_regs,p->uc_reg_count) ||
       eng_agc_writer_set_cx_indirect(&cb,g->state,4) ||
       eng_agc_writer_set_blend(&cb,g->blend,ENG_AGC_BLEND_NONE))return -21;
    for(int i=0;i<(probe?1:2);i++){
        const gw_view *v=views?views+i:NULL;
        loft_uniforms *u=g->constants+i;
        fill_eye(u,v,h,layout);
        if(probe)u->frame[2]=-1;
        const int x=i*GW_EYE_SIZE;
        const gw_density *d=v?v->density:NULL;
        const int first=d?d->first[0]:0,top=d?d->first[1]:0;
        const int right=probe?32:d?d->end[0]:GW_EYE_SIZE;
        const int bottom=probe?32:d?d->end[1]:GW_EYE_SIZE;
        uint32_t ps[16]={0};
        ps[ud.ps_const_table_dword]=(uint32_t)(uintptr_t)g->descriptors[i];
        ps[ud.ps_texture_table_dword]=(uint32_t)(uintptr_t)g->textures;
        if(eng_agc_writer_set_viewport(&cb,g->viewport[i],x,0,GW_EYE_SIZE,GW_EYE_SIZE) ||
           eng_agc_writer_set_scissor(&cb,g->scissor[i],x+first,top,x+right,bottom) ||
           eng_agc_writer_set_user_data_ps(&cb,ps,ud.ps_count) ||
           eng_agc_writer_draw_index_modifier(&cb,6,g->quad,p->draw_modifier))return -22;
    }
    if(!++g->marker)g->marker=1;
    g->fence=0;
    if(eng_agc_writer_flush_color_target(&cb) ||
       eng_agc_writer_release_mem(&cb,(uintptr_t)&g->fence,g->marker) ||
       eng_agc_writer_out_of_space_count())return -23;
    SceAgcSubmit job={.words=g->commands,.count=eng_agc_writer_dwords_written(&cb)};
    if(!job.count || job.count>sizeof g->commands/4)return -24;
    gv_flush_display(g->commands,job.count*4);
    gv_flush_display((const void *)&g->fence,offsetof(loft_gpu,ui)-offsetof(loft_gpu,fence));
    gv_flush_display(g->blend,sizeof g->blend);
    if(sceAgcDriverSubmitDcb(&job))return -25;
    int status=sceAgcSuspendPoint();
    const uint64_t start=psvr2_now_us();
    do{
        gv_flush_display((const void *)&g->fence,sizeof g->fence);
        if(g->fence==g->marker)return status?-26:0;
        sceKernelUsleep(100);
    }while(psvr2_now_us()-start<500000);
    // The allocation is quarantined on timeout. No reuse or early unmap.
    return LOFT_GPU_TIMEOUT;
}

int loft_gpu_start(loft_gpu *g,const loft_map *map,void *const images[3])
{
    void *defaults=sceAgcGetRegisterDefaults();
    if(!defaults || ((uintptr_t)g&16383u))return -10;
    memset(g,0,offsetof(loft_gpu,ui));
    g->pipe.cx_regs=g->cx;g->pipe.sh_regs=g->sh;g->pipe.uc_regs=g->uc;
    int rc=compile_agc_pipeline(&g->pipe,g->shaders,sizeof g->shaders,&loft_metadata);
    if(rc)return rc;
    const eng_agc_user_data_layout_t ud=g->pipe.user_data;
    if(!ud.ps_count || ud.ps_count>16 || ud.ps_const_table_dword<0 || ud.ps_texture_table_dword<0 ||
       (unsigned)ud.ps_const_table_dword>=ud.ps_count || (unsigned)ud.ps_texture_table_dword>=ud.ps_count ||
       ud.ps_const_table_dword==ud.ps_texture_table_dword || ud.vs_const_table_dword>=0)return -11;
    memcpy(g->quad,(uint16_t[]){0,1,2,2,1,3},sizeof g->quad);
    memcpy(g->state,(SceAgcRegister[]){{0x205,0},{0x206,0x43f},{0x200,0},{0x202,0x00cc0010}},sizeof g->state);
    for(int i=0;i<3;i++){
        if(setup_color_target(g->target[i],defaults,images[i],2*GW_EYE_SIZE,GW_EYE_SIZE,0) ||
           eng_agc_build_ssharp(g->textures[i]+8,1,1))return -12;
    }
    if(eng_agc_build_ssharp(g->textures[3]+8,1,1) ||
       eng_agc_build_tsharp_bgra8(g->textures[3],(uintptr_t)g->window,GV_ART_SIZE,GV_ART_SIZE,4*GV_ART_SIZE) ||
       eng_agc_build_tsharp_rgba8(g->textures[0],(uintptr_t)map->colour,LOFT_SIDE,6*LOFT_SIDE,4*LOFT_SIDE) ||
       eng_agc_build_tsharp_r16(g->textures[1],(uintptr_t)map->depth,LOFT_DEPTH,12*LOFT_DEPTH,2*LOFT_DEPTH) ||
       eng_agc_build_tsharp_bgra8(g->textures[2],(uintptr_t)g->ui,GH_WIDTH,GH_HEIGHT,4*GH_WIDTH))return -13;
    for(int i=0;i<2;i++)
        if(eng_agc_build_constant_vsharp(g->descriptors[i],(uintptr_t)&g->constants[i],sizeof(loft_uniforms)))return -14;
    gv_flush_display(map,sizeof *map);
    gv_flush_display(g,offsetof(loft_gpu,commands));
    // Validate a real draw, including descriptor bindings, without displaying the probe.
    gv_flush_display(images[0],65536);
    rc=submit(g,0,NULL,NULL,NULL,true);
    if(rc)return rc;
    gv_flush_display(images[0],65536);
    bool drawn=*(volatile uint32_t*)images[0]==0xffff00ffu;
    memset(images[0],0,65536);
    gv_flush_display(images[0],65536);
    return drawn?0:-15;
}

int loft_gpu_draw(loft_gpu *g,int slot,const gw_view views[2],const gh_home *home,
                  const loft_layout *layout,const uint32_t *picture,uint64_t serial)
{
    if(home && home->window && g->art_id!=home->artwork_id){
        gv_stream_rows(&g->window[0][0],home->window,GV_ART_SIZE,0,GV_ART_SIZE,0,GV_ART_SIZE);
        g->art_id=home->artwork_id;
    }
    if(picture && g->serial!=serial){
        gv_stream_rows(&g->ui[0][0],picture,GH_WIDTH,0,GH_WIDTH,0,GH_HEIGHT);
        g->serial=serial;
    }
    return submit(g,slot,views,home,layout,false);
}
