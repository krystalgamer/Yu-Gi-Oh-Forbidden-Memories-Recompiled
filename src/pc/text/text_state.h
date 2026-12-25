#ifndef MEMORIES_PC_TEXT_STATE_H
#define MEMORIES_PC_TEXT_STATE_H
/* A text box in a save state (chunk "text-streams").
 *
 * The game keeps in each box (gText_aChannels, game memory, so in a state as it lies) the address of the next letter to
 * type. The Library types a card's text, its type and its stars a letter at a time: a state made meanwhile holds that
 * address, and the text may be the port's own, a mod's (a card's name or description, a star's name). Those blocks are
 * somewhere else in the next run of the game: always on a 32-bit build, whose heap moves, and on the others once a mod's
 * texts changed. The box then typed on from whatever was there, or the game stopped at an address with nothing.
 *
 * So the letters still to be typed go into the state, and a load gives them back in a place of its own. Only a plain
 * text does: letters, line breaks, and a card text's color and icon codes. One with other codes (a menu, a dialogue, which
 * jump about in their text) stays as it was, as does one in the game's own memory. A state without the chunk loads as
 * before. */
struct MemoriesState;
void TextState_Streams(struct MemoriesState *state);
#endif
