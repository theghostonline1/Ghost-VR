/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include "../../engine/psvr2/draw.h"

int main(void)
{
    FILE *f=fopen("app/ghost-vr/data/loft/twilight.bin","rb");
    loft_map *map=malloc(sizeof *map);
    assert(map && loft_read(f,map));
    fclose(f);
    gw_pos axes[]={{0,0,-1},{1,0,0},{0,0,1},{-1,0,0},{0,1,0},{0,-1,0}};
    for(int i=0;i<6;i++){
        loft_uv uv=loft_sample(map,gw_at(0,0,0),axes[i]);
        assert(uv.face==i && uv.u==0 && uv.v==0);
        assert(map->depth[i][64][64]>=650);
    }
    assert(loft_project(gw_at(.2f,1,-.4f)).v>0);
    assert(loft_project(gw_at(.2f,-1,-.4f)).v<0);
    loft_layout layout=loft_panels(1,95,375,444);
    assert(layout.count==4 && loft_panels(0,95,375,444).count==1);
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
    for(int y=500;y<=580;y++)for(int x=956;x<=964;x++)pixels[y*GH_WIDTH+x]=0xffff0000;
    for(int y=104;y<319;y++)for(int x=WINDOW_LEFT;x<WINDOW_LEFT+WINDOW_SIZE;x++)pixels[y*GH_WIDTH+x]=0xff00ff00;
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
    free(map);free(out);free(pixels);
    puts("Loft resource, stereo projection, hit coordinates and trigger gating OK");
}
