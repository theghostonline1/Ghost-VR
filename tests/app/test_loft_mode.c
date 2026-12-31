/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 * The choice of a room (Settings > VR view) at the start of the app, and the file with the letters for one. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
static char marker[]="/tmp/gv-loft-test-XXXXXX";
#define GV_LOFT_START_FILE marker
#include "../../engine/psvr2/mode.c"
#include "../../engine/psvr2/fonts.h"

static const char *room="twilight";   /* the one a start should be for */
/* A start of the app is a process of its own: the choice is made once. */
static int start(int refused)
{
    const pid_t pid=fork();
    if(!pid){
        if(refused)gv_loft_refuse();
        gv_loft_begin();
        if(strcmp(gv_loft_room(),gv_loft_wanted()?room:""))_exit(8);
        _exit(gv_loft_started()==gv_loft_wanted()?gv_loft_wanted():9);
    }
    int status=0;
    assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));
    return WEXITSTATUS(status);
}
static void put(const char *text)
{
    FILE *f=fopen(marker,"w");
    assert(f);
    fputs(text,f);
    fclose(f);
}
static void switch_test(void)
{
    const int fd=mkstemp(marker);
    assert(fd>=0);
    close(fd);unlink(marker);
    // Nobody turned it on: every start is one for the TV and nothing is written.
    assert(!start(0) && gv_loft_count(marker)==-1);
    // Turned on: a start counts itself until the menu is up, which sets the count back.
    assert(!gv_loft_set(marker,0,"twilight") && start(0)==1 && gv_loft_count(marker)==1);
    assert(!gv_loft_set(marker,0,"twilight") && start(0)==1 && start(0)==1);
    // Two in a row that never got there: the next is one for the TV again, and stays so.
    assert(gv_loft_count(marker)==GV_LOFT_TRIES && !start(0) && !start(0) && gv_loft_count(marker)==GV_LOFT_TRIES);
    // No memory for it: this start is for the TV, and isn't counted as one that failed.
    assert(!gv_loft_set(marker,0,"twilight") && !start(1) && gv_loft_count(marker)==0);
    // Another room: its name goes with every start until something else is picked, a shorter name too.
    room="under-the-stars-2";
    assert(!gv_loft_set(marker,0,room) && start(0)==1 && gv_loft_count(marker)==1 && start(0)==1);
    room="moon";
    assert(!gv_loft_set(marker,0,room) && start(0)==1 && !gv_loft_set(marker,0,NULL) && start(0)==1);
    // Off removes the file, also a second time.
    assert(!gv_loft_set(marker,-1,NULL) && gv_loft_count(marker)==-1 && !gv_loft_set(marker,-1,NULL) && !start(0));
    // A name becomes part of a path: nothing but letters, digits and -.
    static const char *const bad[]={"","Twilight","../twilight","a/b","a.b","a b","a\n","abcdefghijklmnopqrstuvwxyz-012345"};
    for(size_t i=0;i<sizeof bad/sizeof *bad;i++)assert(!gv_loft_named(bad[i]) && gv_loft_set(marker,0,bad[i])==-1 && gv_loft_count(marker)==-1);
    assert(!gv_loft_named(NULL) && gv_loft_named("abcdefghijklmnopqrstuvwxyz-0123"));
    // A file without a name, or with one that can't be, is a start without a room: the bridge then stays on the TV.
    room="";
    put("0");assert(start(0)==1);
    put("0../../data");assert(start(0)==1);
    // Something else in the file never counts as on.
    put("");assert(!start(0));
    put("x");assert(!start(0));
    put("9");assert(!start(0));
    unlink(marker);
    assert(gv_loft_set("/nonexistent/gv",0,"twilight")==-1 && gv_loft_count("/nonexistent/gv")==-1);
}
static void letters_test(const char *path)
{
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END));
    const long bytes=ftell(f);
    rewind(f);
    uint8_t *data=malloc((size_t)bytes);
    assert(data && fread(data,1,(size_t)bytes,f)==(size_t)bytes);
    fclose(f);
    gv_fonts *fonts=malloc(sizeof *fonts);
    assert(fonts && gv_fonts_read(fonts,data,(size_t)bytes) && fonts->count==64);
    int sizes[64]={0},outfit=0;
    for(int i=0;i<fonts->count;i++){
        const BitmapFont *b=&fonts->font[i];
        assert(b->first==0x20 && b->last==0x7e && b->format==4 && b->extras_count>150);
        assert(b->line_height>b->pixel_size/2 && b->baseline<b->line_height && b->glyphs['M'-0x20].width>5);
        if(!strcmp(fonts->family[i],"Outfit-SemiBold")){outfit++;assert(b->pixel_size>=23 && b->pixel_size<=108);}
        else assert(b->pixel_size>=23 && b->pixel_size<=66);
        for(int k=0;k<i;k++)assert(strcmp(fonts->family[i],fonts->family[k]) || fonts->font[k].pixel_size!=b->pixel_size);
        sizes[i]=b->pixel_size;
    }
    assert(outfit==16 && sizes[0]);
    // Cut short, or with a letter that points outside, there is nothing to use.
    assert(!gv_fonts_read(fonts,data,(size_t)bytes-1000) && !fonts->count);
    assert(!gv_fonts_read(fonts,data,40) && !gv_fonts_read(fonts,data,0));
    gv_font_entry *e=(gv_font_entry *)(void *)(data+16);
    const gv_font_entry good=*e;
    e->bitmap=(uint32_t)bytes+4;assert(!gv_fonts_read(fonts,data,(size_t)bytes));*e=good;
    e->bitmap_bytes=100;assert(!gv_fonts_read(fonts,data,(size_t)bytes));*e=good;
    e->glyphs+=1;assert(!gv_fonts_read(fonts,data,(size_t)bytes));*e=good;
    e->format=3;assert(!gv_fonts_read(fonts,data,(size_t)bytes));*e=good;
    memset(e->family,'a',32);assert(!gv_fonts_read(fonts,data,(size_t)bytes));*e=good;
    data[0]='X';assert(!gv_fonts_read(fonts,data,(size_t)bytes));data[0]='G';
    const uint32_t many=100000;memcpy(data+8,&many,4);assert(!gv_fonts_read(fonts,data,(size_t)bytes));
    free(fonts);free(data);
}
int main(int argc,char **argv)
{
    switch_test();
    if(argc>1)letters_test(argv[1]);
    puts(argc>1?"loft mode: the room, the counting and the letters OK":"loft mode: the room and the counting OK");
    return 0;
}
