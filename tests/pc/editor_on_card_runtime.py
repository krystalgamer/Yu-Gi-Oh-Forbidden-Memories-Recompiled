#!/usr/bin/env python3
"""Live test of what the in-game editor opens on (Cards_OnScreen, src/pc/cards/cards_on_screen.c).

For each case it starts the game with a window (SDL's offscreen driver), brings the
screen up through the control channel, and opens Game > Editor... as a player does:
a click in the menu bar, or, in the click-... cases, a click on the card itself (Game > Edit
a card by clicking it). The editor logs the card it read as it opens
("editor: card on screen N", MEMORIES_TRACE=mods), and the game is then paused,
so the test reads the log and ends the process. N is compared with what the
control channel says of the same screen (the duel's hand and field records,
the Library's state, Build Deck's list).

MEMORIES_SDL_SCRIPT is read once at the start and its first entry's time is a
presented frame number, so each case is played twice: once without the script,
to learn the frame the screen is ready at (printed), then with it.

    python3 tests/pc/editor_on_card_runtime.py [--only NAME] [--executable PATH] [--out DIR]

It needs the built game and the disc (MEMORIES_DISC), as tools/pc/test_card_drops_mod.py does.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pc"))
from yfm_control import ControlError, DUEL_PHASES, Game, MODE, MODE_NAMES, TARGET_CURSOR  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
EXECUTABLE = ROOT / "tmp/pc/game32/memories-pc"
OUT = ROOT / "tmp/pc/editor-on-card"
GAME_MENU = (200, 13)    # the bar's Game at menu scale 1 (menu.c layout_bar)
EDITOR_ITEM = (228, 95)  # its Editor... row
CLICK_GAP = 400         # ms between the two clicks: the duel runs slowly on the test machine
# Where the viewer's card is in a window of scale 2 under the menu bar (it is 140 x 196, at the picture's left), and a
# place in the picture beside it.
ON_CARD, BESIDE = (144, 246), (500, 246)
# A mod that asks where the pointer is every frame: the clicks are its own then.
POINTER_MOD = "pointer-asker"
POINTER_C = """#include "pc/mods/modapi.h"
static const MemoriesModHost *host;
static void frame(void) { int x, y; unsigned buttons; host->pointer(host, &x, &y, &buttons); }
int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    host = from;
    mod->api = MEMORIES_MOD_API;
    mod->frame = frame;
    return 1;
}
"""
LINE = "editor: card on screen "
EXODIA = [17, 18, 19, 20, 21]
SETTINGS = {"menu_scale": 1, "touch_controls": 0}
ENV = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "mods"}
RECORD_SIZE = 0x1C            # sizeof(DuelCardRecord)
DUEL_CARD_SIDE = 15          # a side's records (duel_card_layout.h)
OCCUPIED, FACE_DOWN = 0x8000, 0x1000
LIBRARY_SIZE = 0xBA0          # sizeof(LibraryState): LibraryState_size_must_be_0xba0
LIBRARY_CARDS, LIBRARY_KNOWN = 0x54, 0x80
# CARD_LIST_ROWS_END + 0xC (first) and + 0x18 (cursor), of Build Deck's list (build_deck.h)
LIST_FIRST, LIST_CURSOR = 16 * 723 + 0xC, 16 * 723 + 0x18


class ScreenNotReached(RuntimeError):
    """The screen a case needs was not there: the case fails, it does not pass with 0."""


# --- what the control channel says of the screen -----------------------------

def record(game, index):
    """A gDuel_aCardRecords entry: (card id or None, flags)."""
    card_id, flags = struct.unpack_from("<h8xH", game.peek("gDuel_aCardRecords", 30 * RECORD_SIZE),
                                        index * RECORD_SIZE + 0x0C)
    return (card_id if card_id > 0 and flags & OCCUPIED else None), flags


def hand_record(game, slot):
    side = game.u8("gDuel_bActiveSide")
    table = game.peek("gDuel_abHandCardRecordIndices", 12)
    return table[slot + side * 5]


def field_record(game, row, column):
    side = game.u8("gDuel_bActiveSide")
    grid = game.peek("gDuel_abFieldGridCardRecordIndices", 40)
    return grid[row * 5 + column + side * 20]


def library_state(game):
    return game.peek("gLibrary_State", LIBRARY_SIZE)


def library_cell(game):
    """Library_GetGridCursorCardId's card (no mod here adds variants: a cell is its card)."""
    column = game.u8("gCardGrid_bCursorColumn")
    row = game.u8("gCardGrid_bCursorRow")
    index = (row // 10) * 200 + (row % 10) * 10 + (100 if column >= 10 else 0) + column % 10
    return index + 1


def library_expected(game):
    state = library_state(game)
    if state[0] & 0xF == 2:   # the big view: motion.selected_card_id
        return struct.unpack_from("<h", state, 6)[0]
    card = library_cell(game)
    known = state[LIBRARY_CARDS + card * 4 + 2] & LIBRARY_KNOWN
    return card if known else 0


def library_cell_of(card):
    """The (row, column) of a card's cell: the inverse of Library_GetGridCursorCardId."""
    rest = card - 1
    return (rest // 200) * 10 + rest % 100 // 10, (rest % 200) // 100 * 10 + rest % 10


def shown_card(game):
    """The card of the row under the Build Deck cursor, as the screen shows it: the list's
    own text box is not readable here, so this reads the workspace's list at `base` --
    `first` + `cursor` rows in, the row's card id. None when the list has nothing there."""
    base = int(game.locate("gBuildDeck_pState"))   # the workspace's guest copy, as the table has it
    if not base:
        return None
    # BuildDeckTransitionState.lists is 4 bytes in (build_deck.h): the first pane's list.
    list_at = base + 4
    first = struct.unpack("<h", game.peek(list_at + LIST_FIRST, 2))[0]
    cursor = struct.unpack("<b", game.peek(list_at + LIST_CURSOR, 1))[0]
    if first < 0 or cursor < 0:
        return None
    entry = game.peek(list_at + (first + cursor) * 16, 16)
    card_id, flags = struct.unpack_from("<H", entry, 4)[0], entry[0xD]
    return card_id if flags else None


def build_deck_expected(game):
    """The card the editor must read in Build Deck: the row under the cursor of the
    active pane's list, as the screen shows it (shown_card). The pane is the viewport's
    scroll, which BuildDeck_UpdatePaneTransition sets: 0 the chest, 0x140 the deck
    (build_deck.c). When the workspace cannot be read (gBuildDeck_pState is a host
    pointer in this build), the first card the pane lists is taken instead: the chest
    sorted, or the deck's first."""
    card = shown_card(game)
    if card is not None:
        return card
    saved = game.state()
    listed = [c for c in (saved["deck"] if game.u16("gGraphics_sViewportX") else sorted(saved["chest"])) if c]
    return listed[0] if listed else 0


# --- preparing each screen --------------------------------------------------

# The save's data in guest RAM: the chest by card id - 1, and the player's deck
# (save_data.h; yfm_control's table names them for state()).
CHEST, DECK = "gLibrary_abCardChest", "gDuel_awPlayerDeck"
# One card each, so the row under the cursor is that card whatever the sort or the cursor:
SEED_CHEST, SEED_DECK = (7,), (3,)


def seed(game, chest=SEED_CHEST, deck=SEED_DECK):
    """A fresh test user has no save, so nothing is seen and no list has rows: put
    these cards in the chest and the deck (the Library marks what it owns as seen,
    Library_MarkOwnedCards). Before the screen that reads them opens."""
    counts = bytearray(722)
    for card in chest:
        counts[card - 1] = 1
    game.poke(CHEST, bytes(counts))
    ids = [0] * 40
    for at, card in enumerate(deck):
        ids[at] = card
    game.poke(DECK, struct.pack("<40H", *ids))


def grid_to(game, row, column):
    for _ in range(80):
        at_row, at_column = game.u8("gCardGrid_bCursorRow"), game.u8("gCardGrid_bCursorColumn")
        if (at_row, at_column) == (row, column):
            return
        game.press("down" if at_row < row else "up" if at_row > row
                   else "right" if at_column < column else "left", hold=4, after=10)
    raise RuntimeError(f"the Library's cursor did not reach ({row}, {column})")


def library(game, big=False, known=True):
    """The card the editor must read in the Library: the grid's card (or the big view's),
    or 0 for a card the player has not seen."""
    seed(game)
    game.goto("library")
    game.wait_until(lambda g: g.mode() == MODE["library"], 600, what="the Library")
    game.step(60)   # the screen builds its grid as it opens
    state = library_state(game)
    flags = [state[LIBRARY_CARDS + i * 4 + 2] for i in range(1, 723)]
    if known:
        card = next((i + 1 for i, f in enumerate(flags) if f & LIBRARY_KNOWN), None)
    else:
        card = next((i + 1 for i, f in enumerate(flags) if not f & LIBRARY_KNOWN), None)
    if card is None:
        raise ScreenNotReached(f"the Library has no card {'shown as seen' if known else 'not seen'}")
    grid_to(game, *library_cell_of(card))
    game.step(40)   # the cursor's move settles, and its text box is refreshed with it
    if big:
        game.press("cross", hold=6, after=40)
        game.wait_until(lambda g: library_state(g)[0] & 0xF == 2, 600, what="the card view")
    return library_expected(game)


def open_viewer(game):
    """Triangle opens the card viewer on the Build Deck row under the cursor, which
    publishes the card in gDuel_wViewerCardID (duel_card_viewer.h). It is left open:
    the editor then opens over it, and Up and Down would move the list under it."""
    if game.u8("gDuel_bEffectState") & 0x1F:
        return 0   # an effect is up already
    game.press("triangle", hold=6, after=30)
    try:
        game.wait_until(lambda g: (g.u8("gDuel_bEffectState") & 0x1F) == 2, 300, every=2, what="the viewer")
    except TimeoutError:
        return 0
    card = struct.unpack("<h", game.peek("gDuel_wViewerCardID", 2))[0]
    return card if card > 0 else 0


def build_deck(game, pane=0):
    """In Build Deck, the active pane at `pane` (0 the chest, 1 the deck), and the card
    the editor must read: the row under the cursor, in the viewer opened on it."""
    seed(game)
    game.goto("build_deck")
    if pane:
        # Right puts a chest card into the deck, then the view scrolls to the deck pane
        # (build_deck.c's pane input: Right there, Left back).
        game.press("right", hold=4, after=40)
        game.press("cross", hold=4, after=40)
        game.press("right", hold=10, after=60)
    game.wait_until(lambda g: (g.u16("gGraphics_sViewportX") != 0) == bool(pane), 900, what=f"the pane {pane}")
    game.step(30)
    for _ in range(10):
        card = open_viewer(game)
        if card:
            return card
        game.press("down", hold=4, after=20)
    raise ScreenNotReached(f"no card in the pane {pane}'s rows")


def duel(game):
    game.goto("duel", opponent=1, deck=range(1, 41))
    game.duel_ready()


def hand(game, slot):
    duel(game)
    game.wait_turn(("hand",))
    for _ in range(10):
        at = game.hand_cursor()
        if at == slot:
            break
        game.press("right" if at < slot else "left", hold=4, after=10)
    else:
        raise ScreenNotReached(f"the hand's cursor did not reach slot {slot}")
    card = game.duel()[0]["hand"][slot]
    if not card:
        raise ScreenNotReached(f"the hand has nothing in slot {slot}")
    return card["id"]


def field(game, row, column, face_down=False):
    """The player's face-up monster at (row, column) -- its id -- or, face_down, the
    opponent's card at (row, column) marked face down, which the editor must read as 0
    (the player cannot know it)."""
    duel(game)
    game.play_card(0, face_up=True)
    if face_down:
        # The opponent's card on the field, marked face down in its record (duel_card_layout.h
        # DUEL_CARD_FLAG_FACE_DOWN): the state the editor reads. No turn is played for it.
        found = [(1, i) for i, zone in enumerate(game.duel()[1]["monsters"]) if zone] or                 [(0, i) for i, zone in enumerate(game.duel()[1]["spells"]) if zone]
        # The opponent's first record (its side's block in gDuel_aCardRecords, duel_grid.h),
        # occupied as a card set face down, whether or not it has played one yet: what the
        # editor reads for it.
        row, column = found[0] if found else (1, 0)
        at = (DUEL_CARD_SIDE + column) * RECORD_SIZE
        game.poke("gDuel_aCardRecords", struct.pack("<h8xH", 19, OCCUPIED | FACE_DOWN), at + 0x0C)
    for _ in range(16):
        at_row, at_column = game.u8(0x800E9F58), game.u8(0x800E9F57)
        if (at_row, at_column) == (row, column):
            break
        game.press("down" if at_row < row else "up" if at_row > row
                   else "right" if at_column < column else "left", hold=4, after=16)
    else:
        raise ScreenNotReached(f"the field's cursor did not reach ({row}, {column})")
    if face_down:
        return 0
    card = game.field()[row][column]
    if not card:
        raise ScreenNotReached(f"no card under the cursor at ({row}, {column})")
    return card


def pick_cursor(game):
    """The pick cursor (record 1 of the player's selection records, duel_scene.c's card
    pick from the hand): no card of its own is shown, so the editor must read 0 even
    though the record under it is a card."""
    duel(game)
    game.wait_turn(("hand",))
    # The player's first record, made the pick cursor's, as the hand's pick does
    # (duel_scene.c: record 1 of the side, with the pick's flags): the editor must read no
    # card for it, though the record under it is a card.
    side = int(game.locate("gDuel_abSelectionSides"))
    game.poke("gDuel_pActiveSelectionRecord", struct.pack("<I", side + 1 * 0x1C))
    at = side + 1 * 0x1C
    record_index = game.u8(at + 0x17)
    if record_index != 1:
        raise ScreenNotReached(f"record 1 is not the pick cursor's (record_index {record_index})")
    return 0


def won(game, page=0):
    """The results screen of a duel won with Exodia in the first hand: SPOILS names the card won, which the editor
    opens on, not the one the duel's cursor was left on; the next page names none."""
    game.goto("duel", opponent=1, deck=EXODIA + [2] * 35)
    game.duel_ready(before_deal=lambda g: g.arrange_deck(0, EXODIA))
    game.wait_until(lambda g: g.phase() == DUEL_PHASES["rewards"], 6000, what="the results")
    game.step(200)
    for _ in range(page):
        game.press("right", hold=4, after=60)
    state = game.u32("gDuel_pResultDisplayState")
    if game.u8(state + 0x37) != page:   # DuelResultDisplayState.page_index
        raise ScreenNotReached(f"page {game.u8(state + 0x37)} of the results is up, not {page}")
    card = game.u16(state + 0x3C)       # its dropped_card_id
    if card in EXODIA or not card:
        raise ScreenNotReached(f"card {card} was won: the case needs one that is not in the hand")
    return 0 if page else card


def password(game, digits="89631139"):
    """The Password screen's card, once its password is entered and it has turned in; none while the digits are."""
    game.goto("password")
    game.step(300)
    if not digits:
        return 0
    game.poke("gPassword_abDigits", bytes(map(int, digits)))
    game.press("cross", after=200)
    if game.u16("gPassword_wShopState") & 0x1F != 2:
        raise ScreenNotReached(f"the card does not wait for an answer (state {game.u16('gPassword_wShopState'):#x})")
    return game.u16("gPassword_wCardId")


def battle(game):
    """The 3D battle (Square on the target): the attacker's card, not the defender's."""
    game.goto("duel", opponent=1, deck=[1] * 40)
    game.duel_ready()
    game.wait_turn(("hand",))
    game.play_card(0, face_up=True)
    game.end_turn()
    game.wait_turn(("hand",))
    game.play_card(0, face_up=True)
    game.wait_turn()
    target = next(column for column, card in enumerate(game.field()[1]) if card)
    game.press("cross", hold=4, after=40)   # the monster just played: its targets are offered
    game._cursor_to(TARGET_CURSOR, target, "target")
    game.press_until(lambda g: g.mode() == MODE["animated_battle"], "square", every=40, timeout=1200, what="the 3D battle")
    game.step(200)
    models = struct.unpack("<HHHBBHHHBB", game.peek("gMain_aAnimatedBattleModels", 16))
    if models[0] != 1 or models[5] == 1:
        raise ScreenNotReached(f"the battle's models are {models[0]} and {models[5]}: the attacker should be card 1 alone")
    return 1


def title(game):
    game.wait_until(lambda g: g.resident("main_menu"), 6000, what="the title")
    return 0


CASES = [
    ("title", title, (0, MODE["menu"])),   # the title's own loop runs before Main_Loop starts a mode
    ("library-seen", lambda g: library(g, known=True), MODE["library"]),
    ("library-unseen", lambda g: library(g, known=False), MODE["library"]),
    ("library-view", lambda g: library(g, big=True), MODE["library"]),
    ("build-deck-chest", lambda g: build_deck(g, pane=0), MODE["build_deck"]),
    ("build-deck-deck", lambda g: build_deck(g, pane=1), MODE["build_deck"]),
    ("duel-hand-0", lambda g: hand(g, 0), MODE["duel"]),
    ("duel-hand-1", lambda g: hand(g, 1), MODE["duel"]),
    ("duel-field-own", lambda g: field(g, 2, 0), MODE["duel"]),
    ("duel-field-face-down", lambda g: field(g, 1, 0, face_down=True), MODE["duel"]),
    ("duel-pick-cursor", pick_cursor, MODE["duel"]),
    ("duel-won", won, MODE["duel"]),
    ("duel-won-statistics", lambda g: won(g, page=1), MODE["duel"]),
    ("duel-battle", battle, MODE["animated_battle"]),
    ("password-digits", lambda g: password(g, digits=None), MODE["password"]),
    ("password-card", password, MODE["password"]),
]


# --- one case ---------------------------------------------------------------

def log_card(folder):
    """N of the editor's "card on screen N" line in the run's logs, or None."""
    for name in ("trace.log", "game.log"):
        path = folder / name
        if not path.exists():
            continue
        for text in path.read_text(errors="replace").splitlines():
            at = text.find(LINE)
            if at >= 0:
                return int(text[at + len(LINE):].split()[0])
    return None


def pointer_mod():
    """The folder of mods with POINTER_MOD in it, built for this game."""
    folder = OUT / "mods" / POINTER_MOD
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "pointer_asker.c").write_text(POINTER_C, encoding="utf-8", newline="\n")
    (folder / "mod.json").write_text(json.dumps({"id": POINTER_MOD, "name": "Pointer asker", "version": "1.0",
                                                 "library": "pointer-asker"}), encoding="utf-8", newline="\n")
    subprocess.run([sys.executable, str(ROOT / "tools/pc/build_mod.py"), str(folder), "--target", "i386"], check=True,
                   stdout=subprocess.DEVNULL)
    return folder.parent


def viewer_open(game, pane=0):
    """Build Deck's card viewer with its card in its place, and that card: from the chest, or from the deck's pane,
    where the screen is scrolled."""
    return viewer_still(game, build_deck(game, pane))


def duel_viewer_open(game):
    """The card viewer over a duel, opened with Triangle on the hand's first card, and that card."""
    card = hand(game, 0)
    if open_viewer(game) != card:
        raise ScreenNotReached("the viewer is not on the hand's card")
    return viewer_still(game, card)


def hand_step(game):
    """The hand phase's step (gDuel_bSceneSubStep): 1 waits for the player, 4 picks the place on the field."""
    return game.u8("gDuel_bSceneSubStep") & 0xF if game.u16("gDuel_wSceneStateFlags") & 0xF == 4 else None


def hand_open(slot):
    """A duel's hand with the cursor on its first card, and the card of `slot`, which is another one."""
    def screen(game):
        under = hand(game, 0)
        game.step(30)
        card = game.duel()[0]["hand"][slot]["id"]
        if hand_step(game) != 1 or card == under:
            raise ScreenNotReached(f"the hand does not wait for the player (step {hand_step(game)}), or slot {slot} is no other card")
        return card
    return screen


def hand_covered(game):
    """The same hand under the panel of the place on the field: its cards' objects stay where they were."""
    card = hand_open(2)(game)
    for _ in range(12):
        if hand_step(game) == 4:
            break
        game.press("cross", hold=4, after=40)
    else:
        raise ScreenNotReached(f"the place on the field was not asked for (step {hand_step(game)})")
    game.step(40)
    return card


def hand_hidden(game):
    """The same hand with slot 2 as two players keep it from each other (duel_card_layout.h, the display marker)."""
    card = hand_open(2)(game)
    at = hand_record(game, 2) * RECORD_SIZE + 0x16
    game.poke("gDuel_aCardRecords", struct.pack("<H", struct.unpack("<H", game.peek("gDuel_aCardRecords", 2, at))[0] | 0x2000), at)
    return card


MINE, THEIRS = 5, 20   # the first monster's record on the field, of each side


def field_card(game, index):
    """A field card's id and flags, and whether it is drawn flat over a place of the window (two pixels a dot, the
    menu's bar of 26 above): as it stands, and turned a quarter as in defence."""
    data = game.peek("gDuel_aCardRecords", RECORD_SIZE, index * RECORD_SIZE)
    x, y, card = struct.unpack_from("<hhh", data, 8)
    flags = struct.unpack_from("<H", data, 0x16)[0]

    def over(place, turned):
        dx, dy = place[0] // 2 - x, (place[1] - 26) // 2 - y
        return flags & 0x8400 == 0x8400 and (-4 <= dx < 56 and 4 <= dy < 56 if turned else 0 <= dx < 52 and 0 <= dy < 60)
    return card, flags, over


def field_open(place, index=MINE, defence=False, hidden=False, aiming=False, upright=True, turned=True):
    """The field from above with the free cursor, and the card of `index`. `upright` and `turned` say whether `place`
    is on the card as each of the two stands: the case is of no use when it is not so."""
    def screen(game):
        duel(game)
        game.play_card(0, face_up=True)
        game.step(60)
        if index == THEIRS or aiming:
            game.end_turn()
            game.wait_turn(("hand",))
            game.play_card(0, face_up=True)
            game.step(60)
        if defence:
            game.press("l1", hold=4, after=40)
        if index == THEIRS and not aiming:   # the attack takes the view there by itself
            for _ in range(3):
                game.press("up", hold=4, after=40)
        if hidden:
            at = index * RECORD_SIZE + 0x16
            game.poke("gDuel_aCardRecords", struct.pack("<H", field_card(game, index)[1] | FACE_DOWN), at)
            game.step(2)
        if aiming:
            game.press("cross", hold=4, after=60)
        card, flags, over = field_card(game, index)
        phase, step = game.u16("gDuel_wSceneStateFlags") & 0x400F, game.u8("gDuel_bSceneSubStep") & 0x8F
        if phase != 5 or (step == 0x83) == aiming:
            raise ScreenNotReached(f"phase {phase:#x}, step {step:#x}")
        if flags & 0x8400 != 0x8400 or bool(flags & 0x800) != defence or bool(flags & FACE_DOWN) != hidden:
            raise ScreenNotReached(f"the card's flags are {flags:#x}")
        if over(place, False) != upright or over(place, True) != turned:
            raise ScreenNotReached(f"the click is not where the case has it: card {card}, flags {flags:#x}, at "
                                   f"{struct.unpack('<hh', game.peek('gDuel_aCardRecords', 4, index * RECORD_SIZE + 8))}")
        return card
    return screen


def viewer_still(game, card):
    game.step(60)
    if game.u8("gDuel_bEffectHandlerFlags") & 0x30 != 0x20:   # shown, and not closing (cards_on_screen.c)
        raise ScreenNotReached("the viewer's card is not in its place")
    return card


def library_open(game):
    """The Library's big card, still (LibraryMotionState.card_view_phase 5), and that card."""
    card = library(game, big=True)
    game.wait_until(lambda g: library_state(g)[1] & 0x1F == 5, 1200, what="the Library's card in its place")
    return card


def click_card(executable, label, options, place, opens, script=None, screen=viewer_open):
    """A click at `place` of the window with `screen`'s big card shown, under `options`: the card the editor opens
    on (None: it does not), and what it should be."""
    folder = OUT / label
    settings = dict(SETTINGS, scale=2, **options)
    mods = pointer_mod() if any(key.startswith("mod.") for key in options) else None
    frame, expected, got = 0, None, None
    for run in ("learn", "play"):
        out = folder / run
        out.mkdir(parents=True, exist_ok=True)
        for old_log in ("trace.log", "game.log"):   # they open in append mode: last run's lines are not this one's
            (out / old_log).unlink(missing_ok=True)
        env = dict(ENV, MEMORIES_TRACE="menu,window,mods", MEMORIES_LOG=str(out / "trace.log"),
                   MEMORIES_SCREENSHOT_DIR=str(out))
        if run == "play":
            env["MEMORIES_SDL_SCRIPT"] = script(frame) if script else f"{frame}:click:{place[0]}:{place[1]},+300:shot"
        game = Game(executable, out=out, settings=settings, env=env, headless=False, mods_dir=mods)
        try:
            expected = screen(game)
            frame = frame or game.frame
            if run == "play":
                if game.frame > frame:
                    raise ScreenNotReached(f"the click's frame {frame} was passed while the viewer opened ({game.frame})")
                for _ in range(120):
                    got = log_card(out)
                    if got is not None:
                        break
                    game.step(1)
                # Nothing opened is an answer only once the click was there, and the mod, when one is on.
                log = (out / "trace.log").read_text(errors="replace")
                if f"press b1 at {place[0]},{place[1]}" not in log:
                    raise ScreenNotReached(f"the click at {place} never came")
                if options.get(f"mod.{POINTER_MOD}") and f"{POINTER_MOD}: loaded" not in log:
                    raise ScreenNotReached("the mod that asks for the pointer is not on")
            else:
                frame += 5   # a little after it
        finally:
            if game.process.poll() is None:
                game.process.kill()
                game.process.wait()
            game.close()
    print(f"{label}: the click is at presented frame {frame}")
    return (expected if opens else None), got


def open_editor(executable, label, prepare, modes):
    """The card the editor opens on at `prepare`'s screen, and the one the channel says.
    The screen must be one of the modes `modes` names, and the editor's line must come."""
    modes = (modes,) if isinstance(modes, int) else tuple(modes)
    folder = OUT / label
    folder.mkdir(parents=True, exist_ok=True)
    with Game(executable, out=folder / "learn", settings=SETTINGS, env=ENV, headless=False) as game:
        prepare(game)
        found = game.mode()
        if found not in modes:
            raise ScreenNotReached(f"the {MODE_NAMES.get(modes[-1], modes[-1])} screen: the mode is "
                                   f"{MODE_NAMES.get(found, found)} ({found})")
        frame = game.frame
    print(f"{label}: the screen is ready at presented frame {frame}")
    play = folder / "play"
    play.mkdir(parents=True, exist_ok=True)
    for old_log in ("trace.log", "game.log"):   # the logs open in append mode: last run's lines are not this one's
        (play / old_log).unlink(missing_ok=True)
    # A picture of the window 300 ms after the Editor click, menu included: what a case that
    # does not open shows is looked at there (MEMORIES_SCREENSHOT_DIR, a .bmp).
    env = dict(ENV, MEMORIES_TRACE="menu,window,mods",
               MEMORIES_SDL_SCRIPT=f"{frame}:click:{GAME_MENU[0]}:{GAME_MENU[1]},"
                                   f"+{CLICK_GAP}:click:{EDITOR_ITEM[0]}:{EDITOR_ITEM[1]},+300:shot",
               MEMORIES_SCREENSHOT_DIR=str(play), MEMORIES_LOG=str(play / "trace.log"))
    game = Game(executable, out=play, settings=SETTINGS, env=env, headless=False)
    try:
        expected = prepare(game)
        found = game.mode()
        if found not in modes:
            raise ScreenNotReached(f"the {MODE_NAMES.get(modes[-1], modes[-1])} screen on the second run: the mode is "
                                   f"{MODE_NAMES.get(found, found)} ({found})")
        game.wait_until(lambda g: g.frame >= frame, 600, what="the script's frame")
        # The script's entries fire as frames are presented, and its second click is 400 ms
        # after the first: step on (the editor pauses the game once it is open) until the
        # editor's line is in the log.
        got = None
        while game.u8("gLibrary_State") & 0xF == 1 and game.vblank < frame + 400:
            game.step(1)   # the Library's cursor move settles before the two clicks
        for _ in range(240):
            got = log_card(play)
            if got is not None:
                break
            game.step(1)
        if got is None:
            tail = (play / "trace.log").read_text(errors="replace").splitlines()[-6:]                 if (play / "trace.log").exists() else ["(no trace.log)"]
            raise ScreenNotReached("the editor's line never came: the editor did not open; the log ends: "
                                   + " | ".join(tail))
        return expected, got
    finally:
        # The game is paused under the editor: it is ended, not stepped.
        if game.process.poll() is None:
            game.process.kill()
            game.process.wait()
        game.close()


# A click on the card itself: (name, settings, where, whether the editor opens). The card is 2 to 141 across the picture
# and 24 to 219 down; a 16:9 picture has 53 more columns at its left.
ON, OFF, WIDE = {"card_click_edit": 1}, {"card_click_edit": 0}, {"card_click_edit": 1, "aspect": 2}
CLICKS = [
    ("click-card", ON, ON_CARD, True),
    ("click-corner", ON, (280, 464), True),
    ("click-right-of", ON, (286, 246), False),
    ("click-below", ON, (144, 468), False),
    ("click-beside", ON, BESIDE, False),
    ("click-option-off", OFF, ON_CARD, False),
    ("click-wide", WIDE, (376, 246), True),
    ("click-wide-left-of", WIDE, (60, 246), False),
    ("click-mod-off", dict(ON, **{f"mod.{POINTER_MOD}": 0}), ON_CARD, True),
    ("click-mod-on", dict(ON, **{f"mod.{POINTER_MOD}": 1}), ON_CARD, False),
    # The Game menu open over the picture: the click on the card closes it, and is no click on the card.
    ("click-on-menu", ON, ON_CARD, False, lambda frame: f"{frame}:click:200:13,+300:click:144:246,+300:shot"),
    # The viewer from its other doors: the deck's pane, where the screen is scrolled, and a duel.
    ("click-deck-pane", ON, ON_CARD, True, None, lambda game: viewer_open(game, pane=1)),
    ("click-deck-pane-right-of", ON, (286, 246), False, None, lambda game: viewer_open(game, pane=1)),
    ("click-duel-viewer", ON, ON_CARD, True, None, duel_viewer_open),
    ("click-duel-viewer-right-of", ON, (286, 246), False, None, duel_viewer_open),
    # The hand's cards are 52 x 60, at 14, 74, 134, 194 and 254 across and 146 down; the cursor stays on the first.
    ("click-hand", ON, (320, 378), True, None, hand_open(2)),
    ("click-hand-corner", ON, (636 - 26, 436), True, None, hand_open(4)),
    ("click-hand-gap", ON, (140, 378), False, None, hand_open(2)),
    ("click-hand-above", ON, (320, 312), False, None, hand_open(2)),
    ("click-hand-off", OFF, (320, 378), False, None, hand_open(2)),
    ("click-hand-covered", ON, (320, 378), False, None, hand_covered),
    ("click-hand-hidden", ON, (320, 378), False, None, hand_hidden),
    # The field: my first monster stands at 8, 54 of the picture, theirs at 259, 114 once the cursor is on their side.
    # In defence a card is turned about its middle: it is wider than it stood by 4 on each side, and lower.
    ("click-field", ON, (68, 194), True, None, field_open((68, 194))),
    ("click-field-corner", ON, (118, 252), True, None, field_open((118, 252), turned=False)),
    ("click-field-beside", ON, (124, 194), False, None, field_open((124, 194), upright=False)),
    ("click-field-defence", ON, (124, 194), True, None, field_open((124, 194), defence=True, upright=False)),
    ("click-field-defence-below", ON, (68, 250), False, None, field_open((68, 250), defence=True, turned=False)),
    ("click-field-empty", ON, (200, 194), False, None, field_open((200, 194), upright=False, turned=False)),
    ("click-field-theirs", ON, (570, 314), True, None, field_open((570, 314), index=THEIRS)),
    ("click-field-theirs-hidden", ON, (570, 314), False, None, field_open((570, 314), index=THEIRS, hidden=True)),
    ("click-field-aiming", ON, (570, 198), False, None, field_open((570, 198), index=THEIRS, aiming=True)),
    ("click-field-off", OFF, (68, 194), False, None, field_open((68, 194))),
    # The Library's card is twenty rows higher, 4 to 199: below it is still the viewer's card, and its top is above it.
    ("click-library", ON, ON_CARD, True, None, library_open),
    ("click-library-top", ON, (144, 36), True, None, library_open),
    ("click-library-below", ON, (144, 436), False, None, library_open),
    ("click-library-off", OFF, ON_CARD, False, None, library_open),
]


def main():
    global OUT
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--only", help="the cases whose name starts so")
    parser.add_argument("--executable", type=Path, help="the game to test (default: the build for this host)")
    parser.add_argument("--out", type=Path, help=f"where the runs are kept (default: {OUT})")
    arguments = parser.parse_args()
    executable = (arguments.executable or EXECUTABLE).resolve()
    if not executable.is_file():
        parser.error(f"no game at {executable}")
    if arguments.out:
        OUT = arguments.out.resolve()
    wrong = checked = 0
    runs = [(name, lambda name=name, prepare=prepare, modes=modes: open_editor(executable, name, prepare, modes))
            for name, prepare, modes in CASES]
    runs += [(name, lambda name=name, rest=rest: click_card(executable, name, *rest)) for name, *rest in CLICKS]
    for name, run in runs:
        if arguments.only and not name.startswith(arguments.only):
            continue
        checked += 1
        try:
            expected, got = run()
        except Exception as error:   # a case never takes the others down
            wrong += 1
            print(f"{name}: FAILED ({type(error).__name__}: {error})")
            continue
        ok = got == expected
        wrong += not ok
        print(f"{name}: expected {expected}, got {got}, {'ok' if ok else 'WRONG'}")
    print(f"editor on card: {checked - wrong} of {checked} ok" if not wrong else f"editor on card: {wrong} WRONG")
    return 1 if wrong else 0


if __name__ == "__main__":
    raise SystemExit(main())
