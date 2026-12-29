// SPDX-License-Identifier: GPL-3.0-or-later
// Runs only on the existing TV EGL context. No eye or UI pixels are uploaded.
#pragma once
#include "loft.h"
#include <GL/glcorearb.h>
#include <cstdint>

class LoftSaver {
    GLuint program=0,vao=0;
    GLint phase=-1;
    std::int64_t last=0;
    bool attempted=false;
    void prepare() {
        attempted=true;
        const char* vs=R"(#version 330 core
out vec2 uv;
void main(){
    vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
    uv=p;gl_Position=vec4(p*2.-1.,0.,1.);
})";
        const char* fs=R"(#version 330 core
in vec2 uv;
uniform float time;
out vec4 color;
void main(){
    vec2 at=vec2(.5)+vec2(.36,.33)*sin(vec2(.142,.191)*time+vec2(.4,.1));
    float d=length((uv-at)*vec2(1.77778,1.));
    float glow=1.-smoothstep(.0,.078,d);
    float ring=1.-smoothstep(.0012,.003,abs(d-.027));
    color=vec4(vec3(.07,.105,.18)*(glow*glow*.42+ring*.64),1.);
})";
        program=glCreateProgram();
        if(!program)return;
        for(int i=0;i<2;++i){
            GLuint shader=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
            const char *src=i?fs:vs;
            glShaderSource(shader,1,&src,nullptr);
            glCompileShader(shader);
            glAttachShader(program,shader);
            glDeleteShader(shader);
        }
        glLinkProgram(program);
        GLint ok=0; glGetProgramiv(program,GL_LINK_STATUS,&ok);
        if(!ok){release();return;}
        phase=glGetUniformLocation(program,"time");
        glGenVertexArrays(1,&vao);
    }
public:
    bool active=false;
    bool paint(std::int64_t now,int width,int height) {
        if(active && now-last<100000)return false;
        active=true;last=now;
        if(!attempted)prepare();
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);
        glViewport(0,0,width,height);
        if(!program || !vao){
            glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        }else{
            glBindVertexArray(vao);glUseProgram(program);
            glUniform1f(phase,(float)(now*.000001));
            glDrawArrays(GL_TRIANGLES,0,3);
            glBindVertexArray(0);glUseProgram(0);
        }
        return true;
    }
    void release(){
        if(program)glDeleteProgram(program);
        if(vao)glDeleteVertexArrays(1,&vao);
        program=vao=0;
    }
};
