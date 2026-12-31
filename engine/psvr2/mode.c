/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * See mode.h. gv_loft_wanted runs inside the first malloc: open, read and close, nothing that allocates. */
#include "mode.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef GV_LOFT_START_FILE   /* the host test has its own */
#define GV_LOFT_START_FILE GV_LOFT_FILE
#endif

static int wanted=-1;
static char room_name[GV_ROOM_NAME];

int gv_loft_count(const char *path)
{
    char digit=0;
    const int fd=open(path,O_RDONLY);
    if(fd<0)return -1;
    const ssize_t got=read(fd,&digit,1);
    close(fd);
    return got==1 && digit>='0' && digit<'0'+GV_LOFT_TRIES?digit-'0':GV_LOFT_TRIES;
}
int gv_loft_named(const char *room)
{
    const size_t n=room?strlen(room):0;
    return n && n<GV_ROOM_NAME && strspn(room,"abcdefghijklmnopqrstuvwxyz0123456789-")==n;
}
int gv_loft_set(const char *path,int count,const char *room)
{
    if(count<0)return unlink(path) && errno!=ENOENT?-1:0;
    if(room && !gv_loft_named(room))return -1;
    char text[1+GV_ROOM_NAME];
    text[0]=(char)('0'+(count<GV_LOFT_TRIES?count:GV_LOFT_TRIES));
    const size_t bytes=1+(room?strlen(room):0);
    if(room)memcpy(text+1,room,bytes-1);
    const int fd=open(path,O_WRONLY|O_CREAT|(room?O_TRUNC:0),0666);
    if(fd<0)return -1;
    const ssize_t put=write(fd,text,bytes);
    /* The app writes this as another user than the one that reads and counts it at the next start. */
    chmod(path,0666);
    return close(fd) || put!=(ssize_t)bytes?-1:0;
}
int gv_loft_wanted(void)
{
    if(wanted<0){
        const int count=gv_loft_count(GV_LOFT_START_FILE);
        wanted=count>=0 && count<GV_LOFT_TRIES;
    }
    return wanted;
}
void gv_loft_refuse(void){wanted=0;}
int gv_loft_started(void)
{
    void *volatile first=malloc(16);
    free(first);
    return gv_loft_wanted();
}
void gv_loft_begin(void)
{
    if(!gv_loft_started())return;
    char text[1+GV_ROOM_NAME]={0};
    const int fd=open(GV_LOFT_START_FILE,O_RDONLY);
    if(fd>=0){
        const ssize_t got=read(fd,text,sizeof text-1);
        close(fd);
        if(got>1 && gv_loft_named(text+1))strcpy(room_name,text+1);
    }
    gv_loft_set(GV_LOFT_START_FILE,gv_loft_count(GV_LOFT_START_FILE)+1,NULL);
}
const char *gv_loft_room(void){return room_name;}
