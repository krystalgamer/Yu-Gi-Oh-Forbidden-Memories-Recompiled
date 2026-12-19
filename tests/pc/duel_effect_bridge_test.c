#include "game/duel_effect_object_pool.h"
#include "pc/guest/retail_image.h"
#include "pc/debug/log.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
unsigned char gDuelEffect_bRequestFinished;
static int calls;
static DuelEffectRequest *wanted;
unsigned Memories_PresentedFrames(void){return 0;}
int Log_Wanted(LogChannel c){(void)c;return 0;}
void Log_Printf(LogChannel c,const char*f,...){(void)c;(void)f;}
int RetailImage_Verified(RetailImageId id){assert(id==RETAIL_IMAGE_DUEL_EFFECTS);return 1;}
int FusionAnim_Effect(void){return 0;}
int Stars_EffectCell(int s,int*t,int*u,int*v,int*c){(void)s;(void)t;(void)u;(void)v;(void)c;return 0;}
int Memories_MipsTry(unsigned a,const unsigned*b,unsigned n,unsigned*r){(void)a;(void)b;(void)n;(void)r;abort();}
void duel_effects__DuelEffect_DispatchRequest(int id,int phase,void*buffer,DuelEffectRequest*request)
{
 assert(id==-7 && phase==-123 && (uintptr_t)buffer==0x80018000u && request==wanted);calls++;
}
extern void DuelEffect_DispatchRequest(int,int,void*,DuelEffectRequest*);
int main(void){DuelEffectRequest request={0};wanted=&request;DuelEffect_DispatchRequest(-7,-123,(void*)(uintptr_t)0x80018000u,&request);assert(calls==1);puts("Exact effect import ABI delegates to real retail-verification gate");}
