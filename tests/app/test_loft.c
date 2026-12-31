/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include "../../engine/psvr2/focus.h"

static void check_focus(void)
{
    psvr2_pose head={.quat={0,0,0,1}};
    psvr2_pose eyes[2]={head,{.quat={0,0,0,-1}}};
    const float fov[2][4]={{1.1f,.9f,1,1},{.9f,1.1f,1,1}};
    uint8_t sample[56]={56};
    float uv[2][2];
    vr_density_clock clock={0};
    sample[8]=42;
    sample[16]=1;
    memcpy(sample+20,(float[]){.6f,0,-.8f},12);
    assert(loft_gaze_focus(sample,&clock,70000,&head,eyes,fov,uv));
    assert(fabsf(uv[0][0]-.925f)<.001f && fabsf(uv[1][0]-.825f)<.001f);
    assert(!loft_gaze_focus(sample,&clock,120000,&head,eyes,fov,uv));
    sample[8]++;
    sample[16]=0;
    assert(!loft_gaze_focus(sample,&clock,130000,&head,eyes,fov,uv));
    sample[16]=1;
    assert(loft_gaze_focus(sample,&clock,130100,&head,eyes,fov,uv));
    loft_layout layout=loft_panels(3,188,1216,0);
    assert(layout.count==3 && loft_panels(3,188,0,0).count==1);
    for(int e=0;e<2;e++){
        vr_density_eye plan;
        assert(vr_density_plan(4096,4096,uv[e],&plan));
        gw_view v=gw_view_of(NULL,4096,4096,4096,fov[e],eyes[e]);
        int old_left=plan.x.lo;
        loft_cover_text(&plan,&v,&layout);
        assert(plan.x.lo<old_left && plan.x.hi==4096);
        for(int i=0;i<layout.count;i++)for(int k=0;k<4;k++){
            loft_plane p=layout.plane[i];
            gw_xy pt=gw_linear_pixel(&v,loft_at(p,k&1,(k&2?p.bottom:p.top)/(float)GH_HEIGHT));
            assert(pt.x>=plan.x.lo && pt.x<=plan.x.hi && pt.y>=plan.y.lo && pt.y<=plan.y.hi);
        }
        gw_density d;
        gw_density_apply(&d,plan,true);
        v.density=&d;
        for(int axis=0;axis<2;axis++)for(int j=d.first[axis];j<d.end[axis];j++)
            assert(gw_stored(&v,axis,d.rect[axis][j])==j+.5f);
    }
}

/* A room cut short anywhere, or with something behind it, is no room: the headset stays with the TV then. */
static void check_damaged(loft_map *map)
{
    FILE *f=fopen("app/ghost-vr/data/loft/twilight.bin","rb");
    assert(f && !fseek(f,0,SEEK_END));
    const size_t bytes=(size_t)ftell(f);
    rewind(f);
    uint8_t *room=calloc(bytes+1,1);
    assert(room && fread(room,1,bytes,f)==bytes);
    fclose(f);
    const size_t cuts[]={9,8+sizeof map->depth+2,8+sizeof map->depth+4+1000,bytes-1,bytes+1};
    for(int i=0;i<5;i++){
        f=tmpfile();
        assert(f && fwrite(room,1,cuts[i],f)==cuts[i]);
        rewind(f);
        assert(!loft_read(f,map));
        fclose(f);
    }
    // A face that is no picture, and one of another size.
    assert(!loft_face(room,1000,map->colour) && !loft_face(room,0,map->colour));
    free(room);
    f=fopen("app/ghost-vr/data/loft/twilight.bin","rb");
    assert(loft_read(f,map));
    fclose(f);
}

int main(void)
{
    check_focus();
    assert(gv_window_layer(1,640,640) && gv_window_layer(1,620,620));
    assert(!gv_window_layer(1,1920,1080) && !gv_window_layer(2,640,640));
    assert(!gv_window_layer(0,0,0));
    const uint32_t hub=0xff786534;
    assert(loft_intake(hub,0,0,1,1)==hub);
    assert(loft_intake(hub,.45f,0,1,0)!=loft_intake(hub,.45f,0,1,.3f));
    assert(loft_intake(hub,.735f,0,1,0)!=loft_intake(hub,.735f,0,3,0));
    FILE *f=fopen("app/ghost-vr/data/loft/twilight.bin","rb");
    loft_map *map=malloc(sizeof *map);
    assert(map && loft_read(f,map));
    fclose(f);
    f=tmpfile();
    assert(f && fwrite("GVRLOFT1",1,8,f)==8);
    rewind(f);
    assert(!loft_read(f,map));
    fclose(f);
    check_damaged(map);
    assert(GH_WIDTH==2880 && GH_HEIGHT==1620 && GW_EYE_SIZE==4096);
    assert(LOFT_SIDE==2560 && LOFT_DEPTH==256);
    gw_pos axes[]={{0,0,-1},{1,0,0},{0,0,1},{-1,0,0},{0,1,0},{0,-1,0}};
    for(int i=0;i<6;i++){
        loft_uv uv=loft_sample(map,gw_at(0,0,0),axes[i]);
        assert(uv.face==i && uv.u==0 && uv.v==0);
        assert(map->depth[i][64][64]>=650);
    }
    assert(!memcmp(map->depth[3],map->visibility[3],sizeof map->depth[3]));
    {
        float x=3.28f,z=-1.64f;
        loft_uv uv=loft_sample(map,gw_at(.1f,0,0),gw_at(x,-.78f,z));
        assert(uv.face==1 && fabsf(uv.u-z/(x+.1f))<.001f);
    }
    assert(loft_project(gw_at(.2f,1,-.4f)).v>0);
    assert(loft_project(gw_at(.2f,-1,-.4f)).v<0);
    loft_layout layout=loft_panels(1,143,562,665);
    assert(layout.count==4 && loft_panels(0,143,562,665).count==1);
    assert(loft_panels(1,-1,380,441).count==1);
    assert(loft_panels(2,95,0,0).count==2);
    for(int i=0;i<layout.count;i++){
        loft_plane p=layout.plane[i];
        float u=.34f,v=.5f*(p.top+p.bottom)/GH_HEIGHT;
        gw_pos aim=loft_at(p,u,v);
        for(int j=-1;j<=1;j++){
            gw_pos o=gw_at(j*.032f,.001f,.01f);
            gw_ray ray={o,gw_unit(gw_minus(aim,o))};
            float a,b;
            assert(loft_hit(&layout,ray,&a,&b)==i);
            assert(fabsf(u-a)<1e-5f && fabsf(v-b)<1e-5f);
        }
    }
    loft_layout search=loft_panels(4,1117,0,0);
    assert(search.split==1117 && search.plane[1].distance<search.plane[0].distance);
    for(int k=0;k<2;k++){
        float x=k?.18f:.7f,u,v;
        gw_ray ray={.o={0,0,0},.d=loft_at(search.plane[k],x,.5f)};
        assert(loft_hit(&search,ray,&u,&v)==k && fabsf(u-x)<.0001f);
    }
    gh_home home={.center.base={0,0,0,1}};
    psvr2_controller c[2]={{.source=1,.connected=1,.tracked=1,.pose.quat={.242f,0,0,.9703f},.trigger=1}};
    loft_point(&home,&layout,c,20000);
    assert(home.hand[0].hit && !home.hand[0].press);
    c[0].trigger=0;
    loft_point(&home,&layout,c,40000);
    c[0].trigger=1;
    loft_point(&home,&layout,c,60000);
    assert(home.hand[0].press);
    loft_point(&home,&layout,c,80000);
    assert(!home.hand[0].press);
    gh_suspend_input(&home);
    loft_point(&home,&layout,c,100000);
    assert(!home.hand[0].press);
    loft_layout library=loft_panels(5,143,562,665);
    gh_suspend_input(&home);
    c[0].pose.quat[0]=.7071068f;
    c[0].pose.quat[3]=.7071068f;
    c[0].trigger=0;
    loft_point(&home,&library,c,120000);
    c[0].trigger=1;
    loft_point(&home,&library,c,140000);
    assert(home.hand[0].cycle && !home.hand[0].press);
    loft_point(&home,&layout,c,160000);
    assert(!home.hand[0].cycle && !home.hand[0].press);
    uint32_t *pixels=calloc(GH_WIDTH*GH_HEIGHT,4),*out=calloc(1024*1024,4);
    assert(pixels && out);
    assert(loft_ui(pixels,layout.plane[0],0,0,0xffaabbcc)==0xffaabbcc);
    pixels[0]=0xffff0000;
    assert(loft_ui(pixels,layout.plane[1],0,0,0)==0xff0000ff);
    const float fov[]={1,1,1,1};
    // Equal-colour patches can span both eye samples. Check signed disparity,
    // a whole scanline, and a known image marker in both projections.
    memset(&home,0,sizeof home);
    uint32_t line[1024];
    for(int y=GH_HEIGHT/2-40;y<=GH_HEIGHT/2+40;y++)for(int x=GH_WIDTH/2-4;x<=GH_WIDTH/2+4;x++)pixels[y*GH_WIDTH+x]=0xffff0000;
    uint32_t *window=calloc(GV_ART_SIZE*GV_ART_SIZE,4);
    assert(window);
    const uint32_t hero[4]={0xff123456,0xff00ff00,0xff00ff00,0xff123456};
    loft_crop(window,hero,4,1);
    assert(!window[0] && window[(GV_ART_SIZE/2)*(GV_ART_SIZE+1)]==0xff00ff00);
    home.window=window;
    for(int i=0;i<2;i++){
        psvr2_pose eye={.pos={i?.032f:-.032f,0,0},.quat={0,0,0,1}};
        gw_view view=gw_view_of(out,1024,1024,1024,fov,eye);
        loft_draw(&view,map,&layout,&home,pixels);
        loft_uv uv=loft_sample(map,gw_read(eye.pos),axes[0]);
        assert(i?uv.u>0:uv.u<0);
        uint32_t *row=out+512*1024;
        if(!i)memcpy(line,row,sizeof line);
        else assert(memcmp(line,row,sizeof line)!=0);
        assert(out[431*1024+512]==0xff00ff00);
        gw_xy mark=gw_pixel(&view,gw_eye(&view,loft_at(layout.plane[3],.5f,.5f)));
        assert(i?mark.x<512:mark.x>512);
        assert(out[(int)mark.y*1024+(int)mark.x]==0xff0000ff);
    }
    // A Library surface and a modal must work without reserving any
    // clickable menu pixels for the window. Removing the art reveals sky.
    gw_view front=gw_view_of(out,1024,1024,1024,fov,(psvr2_pose){.quat={0,0,0,1}});
    for(int section=0;section<=3;section++){
        loft_layout page=loft_panels(section,143,562,665);
        home.window=window;
        loft_draw(&front,map,&page,&home,pixels);
        assert(out[431*1024+512]==0xff00ff00);
        home.window=NULL;
        loft_draw(&front,map,&page,&home,pixels);
        assert(out[431*1024+512]!=0xff00ff00);
    }
    free(window);
    // The full-density centre must survive exactly, even when streamed in
    // short strips. Keep the practical lights independent of UI content.
    gw_density density;
    gw_density_init(&density);
    assert(density.rect[0][2048]==2048.5f && density.rect[1][2048]==2048.5f);
    vr_density_eye plan;
    float table[GW_EYE_SIZE];
    const float centre[2]={.5f,.5f};
    assert(vr_density_plan(GW_EYE_SIZE,GW_EYE_SIZE,centre,&plan));
    for(int k=0;k<2;k++){
        vr_density_axis axis=k?plan.y:plan.x;
        assert(axis.lo==density.band[k].lo && axis.hi==density.band[k].hi);
        assert(abs(axis.lo+axis.hi-axis.size)<=2);
        vr_density_table(table,axis);
        for(int i=1400;i<2700;i++){
            assert(density.rect[k][i]==i+.5f);
            assert(table[i]*axis.size==i+.5f);
        }
        for(int i=1;i<axis.size;i++)assert(table[i]>table[i-1]);
    }
    gw_view lamp=gw_view_of(out,1024,1024,1024,fov,(psvr2_pose){.quat={0,0,0,1}});
    memset(out,0,1024*1024*4);
    loft_practicals(&lamp,map,0);
    uint32_t *lit=malloc(1024*1024*4);
    assert(lit);
    memcpy(lit,out,1024*1024*4);
    memset(out,0,1024*1024*4);
    loft_practicals(&lamp,map,7);
    int fan=0,spill=0,upper=0,lower=0;
    for(int y=0;y<1024;y++)for(int x=0;x<1024;x++){
        if(lit[y*1024+x]==out[y*1024+x])continue;
        if(x<48 && y>470 && y<580){
            fan++;
            if(y>=512 && y<525)upper++;
            if(y>=542 && y<558)lower++;
        }
        if(x>270 && x<760 && y>660 && y<750)spill++;
    }
    assert(fan>100 && upper>30 && lower>30 && spill>100);
    // Compare the same dense strip to a full-size buffer with absolute row indices.
    free(lit);
    int width=GW_EYE_SIZE;
    uint32_t *full=calloc((size_t)width*width,4),*strip=calloc(width*16,4);
    assert(full && strip);
    gw_view band=gw_view_of(full,width,width,width,fov,(psvr2_pose){.quat={0,0,0,1}});
    band.density=&density;
    band.from=2043;band.to=band.from+16;
    loft_draw(&band,map,&layout,&home,pixels);
    band.first_row=band.from;band.pixels=strip;
    loft_draw(&band,map,&layout,&home,pixels);
    assert(!memcmp(full+width*band.from,strip,width*16*4));
    assert(strip[5*width+width/2]>>24==255);
    free(full);free(strip);
    free(map);free(out);free(pixels);
    puts("Loft resource, stereo projection, hit coordinates and trigger gating OK");
}
