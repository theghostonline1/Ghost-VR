/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * A room's picture for Settings > VR view, drawn from its file the way the headset sees it when you look straight ahead:
 *   cc -std=gnu11 -O2 -Icore -Ipc/ps5xr/runtime/src -Iengine/playden/third_party/stb \
 *      tools/loft/picture.c engine/psvr2/room.c -lm -o engine/out/picture
 *   engine/out/picture app/ghost-vr/data/loft/twilight.bin > engine/out/twilight.ppm
 *   ffmpeg -i engine/out/twilight.ppm -vf scale=640:360:flags=lanczos app/ghost-vr/assets/room-twilight.png */
#include <stdio.h>
#include <stdlib.h>
#include "../../engine/psvr2/draw.h"
#include "../../engine/psvr2/practicals.h"
enum { SIDE=1920, HIGH=1080 };
int main(int argc,char **argv)
{
    FILE *f=argc>1?fopen(argv[1],"rb"):NULL;
    loft_map *map=malloc(sizeof *map);
    uint32_t *out=calloc(SIDE*SIDE,4);
    if(!f || !map || !out || !loft_read(f,map))return fprintf(stderr,"picture: no room in %s\n",argc>1?argv[1]:"(no file)"),1;
    const float fov[]={1,1,1,1};
    const gw_view view=gw_view_of(out,SIDE,SIDE,SIDE,fov,(psvr2_pose){.quat={0,0,0,1}});
    loft_background(&view,map);
    loft_practicals(&view,map,1);
    printf("P6 %d %d 255\n",SIDE,HIGH);
    for(int y=(SIDE-HIGH)/2;y<(SIDE+HIGH)/2;y++)for(int x=0;x<SIDE;x++)fwrite(out+(size_t)y*SIDE+x,1,3,stdout);
    return 0;
}
