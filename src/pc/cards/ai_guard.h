#ifndef MEMORIES_PC_CARDS_AI_GUARD_H
#define MEMORIES_PC_CARDS_AI_GUARD_H
/* The AI script guard: a decision that never ends is ended.
 *
 * AiScript_Run (src/game/ai_script.c) runs a script's commands and returns 0
 * while it does not end. A modified script (a romhack's or a data mod's
 * WA_MRG.MRG), or another mod's hook that returns 0 without running
 * anything, can keep it from ever ending: the opponent then draws and does
 * nothing for ever. This counts what a decision does and, past a limit,
 * ends it with the game's own fallback AI, Ai_SelectHandPlay for a hand
 * decision and Ai_SelectFieldPlay for a field one (src/game/duel_scene.c).
 * They are retail code that nothing called any more, and they fill
 * gAi_Selection in the format the action controllers already read.
 *
 * The counts are commands since AiScript_Init (not frames, not time), and
 * consecutive AiScript_Run calls that returned 0 without running one. The
 * limit is 30 times the largest count the original script ran (hand 287,
 * field 1008: notes/ai-scripts.md), and for the rest of a duel that the
 * guard has already ended a decision, ten times the largest (the field
 * script's count grows with the board, so a full board must not trip it).
 *
 * Past 4 * 1008 commands a frame runs 4000 commands instead of the port's
 * 32 (AI_GUARD_FRAME_COMMANDS, ai_script.c). That is meant: the frame's work
 * grows four times the largest original count, so a stuck decision is ended
 * in seconds rather than the 90 it took, and a script that is still making
 * progress at that many commands is not the original's anyway.
 *
 * MEMORIES_AI_GUARD=<n> sets the limit, for tests.
 *
 * The log line and the notice say what happened once a duel; the counters go
 * with a save state. Everything here is port code, in MEMORIES_PC builds
 * only. */

/* A new decision: AiScript_Init was called for a hand or a field script
 * (`base` is the script's buffer, `script` 0 for the hand and 1 for the
 * field, `from_disc` 1 when the buffer was just loaded off the disc -- the
 * hand's staging buffer and the field's script always are, Duel_InitScene
 * reloads both every duel -- so its sectors can be hashed as they come). */
void AiGuard_Init(const void *base, int script, int from_disc);
/* One command ran (after AiScript_Run's dispatch): counts it. */
void AiGuard_Command(void);
/* Whether the decision is past 4 * 1008 commands (four times the field
 * script's largest count): AiScript_Run then lets a frame run 4000 commands
 * instead of AI_SCRIPT_FRAME_COMMANDS. */
int AiGuard_OverLimit(void);
/* AiScript_Run returned 0: one more call that did not end the decision. */
void AiGuard_Idle(void);
/* Whether the decision is over its limit: AiScript_Run must end it now. */
int AiGuard_Tripped(void);
/* The AI script's end, forced: `end` is what the caller returns instead of
 * AiScript_Run's 0 (1 for the hand, 3 for the field, 2 for the field's play,
 * when the turn can go on). The hand's play is Ai_SelectHandPlay's, or the
 * guard's own simple one for a hand it cannot serve; a hand holding no card
 * at all leaves the hand phase the way the game does (an empty selection and
 * the phase's end, so the field phase follows) and returns 0. The field's is
 * Ai_SelectFieldPlay's, and 3 when it found nothing to do (no card to act
 * with, or 20 field plays this turn already). Called once per decision. */
void AiGuard_End(int *end);
/* The commands the original scripts ran at most, per script (0 hand, 1
 * field), and the limit a duel uses. */
int AiGuard_OriginalMax(int script);
int AiGuard_Limit(void);
/* A duel's start: forget the scripts hashed and the shortened limit
 * (Duel_InitScene, only when the duel really starts: a return from an
 * animated battle keeps them). */
void AiGuard_DuelStart(void);

#endif
