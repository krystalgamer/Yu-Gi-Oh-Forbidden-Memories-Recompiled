#ifndef MEMORIES_PC_GUEST_STATE_GAP_H
#define MEMORIES_PC_GUEST_STATE_GAP_H
/* At each place a state can be taken (a VSync(0) from game code; both
 * backends' state points): how long the game went since the one before, in
 * VBlanks, traced as MEMORIES_TRACE=state when it is half a second or more or
 * the longest so far, with the mode byte (gMain_bActiveModeState) it ended in. That is the longest a seek
 * may have to run from the checkpoint before it, whatever the interval
 * between checkpoints (notes/pc-build.md, "States in memory"). */
void Memories_StateNoteGap(unsigned mode);
/* A state is being loaded: the next state point is the state's, and the
 * VBlanks between it and the one before the load are no gap (a seek forward
 * would otherwise be the longest). */
void Memories_StateGapRestart(void);
#endif
