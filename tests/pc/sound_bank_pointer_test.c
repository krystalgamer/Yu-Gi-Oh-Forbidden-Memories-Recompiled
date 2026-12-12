#include "types.h"
#include "game/sound.h"
#include "pc/guest/translated_runtime.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
extern s32 SD_EnqueueCdPlay(u16,s32);
extern void SD_EnqueueCdSeek(s32);
static SDCommand captured;
static int enqueues,resets,pans;
void SD_DropQueuedCdPlayCommands(void) { resets++; }
void SD_ResetCdPan(void) { pans++; }
s32 SD_EnqueueCommand(SDCommand *command) { captured=*command; enqueues++;return 1; }
int main(void) {
 MemoriesMemory *memory=calloc(1,sizeof(*memory));assert(memory && !GuestRuntime_Bind(memory));
 SDValue *state=Memories_Resolve(memory,0x801e1618,sizeof(*state),4);
 u8 *global=Memories_Resolve(memory,0x8009b45c,4,4);assert(state&&global);Memories_WriteLE32(global,0x801e1618);
 state->s_bSD_DATA_SOURCE=0xc0;
 for(unsigned alias=0;alias<3;alias++) {
  u32 address=(u32[]){0x001c2000,0x801c2000,0xa01c2000}[alias];
  u8 *table=Memories_Resolve(memory,address,12,4);assert(table);
  Memories_WriteLE32(table,4);Memories_WriteLE32(table+4,0x230002);
  for(unsigned bank=0;bank<3;bank++)state->s_apbSD_CD_DESCRIPTOR_BANK[bank]=(SDCdDescriptorBank *G32)(uintptr_t)address;
  for(unsigned kind=0;kind<3;kind++) {
   u16 code=(u16)(0x8007+kind*0x1000);
   assert(SD_EnqueueCdPlay(code,0x80)==1);
   assert(captured.command==0x24 && captured.value==7 && captured.args.raw.arg0==4);
   assert((u32)captured.args.raw.arg2==address+8 && captured.args.raw.arg1==(s32)(0x50+kind*0x10));
   SD_EnqueueCdSeek(code);assert(captured.command==0x21 && captured.args.raw.arg0==4);
   assert((u32)captured.args.raw.arg2==address+8 && Memories_ReadLE32(table+4)==0x230002);
  }
 }
 assert(enqueues==18 && resets==18 && pans==9);
 GuestRuntime_Reset();free(memory);puts("Real sound bank commands read four-byte table words across three guest aliases");return 0;
}
