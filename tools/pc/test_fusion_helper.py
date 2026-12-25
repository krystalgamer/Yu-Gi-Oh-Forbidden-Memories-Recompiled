#!/usr/bin/env python3
"""Live fusion-helper smoke test (built Linux SDL game and user-supplied disc).

Uses SDL's offscreen GL driver by default. Artifacts, settings, states and
screenshots stay in tmp/pc/fusion-helper-smoke; no player saves are touched.
"""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tmp/pc/fusion-helper-smoke"
PICKS = "6570:0010,6576:0000,6590:0020,6596:0000,6610:0010,6616:0000"
WRONG = "6570:0010,6576:0000,6590:0020,6596:0000,6602:0020,6608:0000,6620:0010,6626:0000"
SUMMON = PICKS + ",6640:8000,6646:0000,6700:4000,6706:0000"


def chunks(path):
    """A save state's parts by their tags."""
    data, at, found = path.read_bytes(), 16, {}
    while at + 20 <= len(data):
        tag = data[at:at + 16].split(b"\0")[0].decode("latin1")
        size, = struct.unpack_from("<I", data, at + 16)
        found[tag] = data[at + 20:at + 20 + size]
        at += 20 + size
    return found


def same_duel(a, b, message):
    """Two runs end in the same state: cards, memory, both random seeds and all."""
    a, b = chunks(OUT / a / "end.state"), chunks(OUT / b / "end.state")
    differ = sorted(tag for tag in a.keys() | b.keys() if a.get(tag) != b.get(tag))
    assert len(a["rng"]) == 4 and len(a["mod-rng"]) == 4 and not differ, f"{message}: {differ}"


TEXT = {b"\xf8\xf6\xf2": "white", b"\xa0\xd6\x8f": "green", b"\x7c\x86\xe8": "red"}


def panel_pixels(path, color="white"):
    data = path.read_bytes()
    offset, = struct.unpack_from("<I", data, 10)
    width, height = struct.unpack_from("<ii", data, 18)
    bits, = struct.unpack_from("<H", data, 28)
    assert data[:2] == b"BM" and bits in (24, 32)
    stride = ((width * bits + 31) // 32) * 4
    return sum(data[offset + y * stride + x * (bits // 8):
                    offset + y * stride + x * (bits // 8) + 3] == next(k for k, v in TEXT.items() if v == color)
               for y in range(abs(height)) for x in range(width))


def strip(label):
    """The top of a run's picture, where the helper writes: every pixel."""
    data = max((OUT / label).glob("*.bmp"), key=lambda p: p.stat().st_mtime_ns).read_bytes()
    offset, = struct.unpack_from("<I", data, 10)
    width, height = struct.unpack_from("<ii", data, 18)
    bits, = struct.unpack_from("<H", data, 28)
    stride = ((width * bits + 31) // 32) * 4
    rows = [data[offset + y * stride:offset + (y + 1) * stride] for y in range(abs(height))]
    return (rows[::-1] if height > 0 else rows)[:abs(height) // 5]


def run(label, frame, sequence="", state=None, mode=1, mods=None, color="white"):
    folder = OUT / label
    folder.mkdir(parents=True, exist_ok=True)
    settings = folder / "settings.txt"
    settings.write_text(f"fusion_helper={mode}\nscale=4\nmod.3d-monsters=0\n"
                        "mod.hand-camera=0\nmod.ai-hard-mode=0\n")
    env = {key: value for key, value in os.environ.items() if not key.startswith("MEMORIES_")}
    env.update(SDL_VIDEODRIVER=os.environ.get("SDL_VIDEODRIVER", "offscreen"),
               MEMORIES_DETERMINISTIC="1", MEMORIES_NO_AUDIO="1", MEMORIES_NO_GAMEPAD="1",
               MEMORIES_SPEED="-1", MEMORIES_SETTINGS=str(settings), MEMORIES_USER_DIR=str(folder / "user"),
               MEMORIES_TRACE_MODS="1",  # what the code mods below log
               MEMORIES_INPUT=sequence, MEMORIES_WINDOW_SHOT=str(frame), MEMORIES_DUMP_FRAME=str(frame + 1),
               MEMORIES_SCREENSHOT_DIR=str(folder), MEMORIES_DUMP_PATH=str(folder / "game.ppm"),
               MEMORIES_SAVE_STATE=f"{frame}:{folder / 'end.state'}")
    if "MEMORIES_DISC" in os.environ:
        env["MEMORIES_DISC"] = os.environ["MEMORIES_DISC"]
    if state:
        env["MEMORIES_LOAD_STATE"] = str(state)
    if mods:
        env["MEMORIES_MODS_DIR"] = str(mods)
    with (folder / "run.log").open("w") as log:
        subprocess.run([str(ROOT / "tmp/pc/game32/memories-pc")], cwd=ROOT, env=env,
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    shot = max(folder.glob("*.bmp"), key=lambda p: p.stat().st_mtime_ns)
    return chunks(folder / "end.state")["memory"], panel_pixels(shot, color)


# Code mods. "numbers" touches what a mod that only shows ATK and DEF does, and
# tells of each fusion the game makes; "rules" lets nothing fuse, where the
# duel, the CPU and the helper all ask (notes/fusion-helper.md).
NUMBERS = """
extern s32 Duel_CalcCardStats(DuelCardRecord *card);
static void *original;
static s32 stats(DuelCardRecord *card) { return ((s32 (*)(DuelCardRecord *))original)(card); }
static void fused(MemoriesModEvent *event)
{ if (event->phase == MEMORIES_AFTER && event->result) host->log(host, "fusion made %d", event->result); }
static int start(void)
{
    return host->hook(host, (void *)Duel_CalcCardStats, (void *)stats, &original) &&
        host->subscribe(host, MEMORIES_EVENT_FUSION, 0, fused);
}
"""
# By code, 1000 more ATK for Mystical Sand, the card the picks make; and the same written in a mod.json.
BOOSTS = """
extern s32 Duel_CalcCardStats(DuelCardRecord *card);
static void *original;
static s32 stats(DuelCardRecord *card)
{
    s32 value = ((s32 (*)(DuelCardRecord *))original)(card);
    return card->card_id == 531 ? (value & ~0xFFFF) | ((value & 0xFFFF) + 1000) : value;
}
static int start(void) { return host->hook(host, (void *)Duel_CalcCardStats, (void *)stats, &original) != 0; }
"""
# The whole screen that places a card, left as it is: no question the helper can ask.
PLACES = """
extern void DuelScene_UpdateCardPlacement(void);
static void *original;
static void place(void) { ((void (*)(void))original)(); }
static int start(void) { return host->hook(host, (void *)DuelScene_UpdateCardPlacement, (void *)place, &original) != 0; }
"""
RULES = """
extern int CardRules_Fusion(int a, int b);
static void *original;
static int none(int a, int b) { (void)a; (void)b; host->log(host, "asked"); return 0; }
static int start(void) { return host->hook(host, (void *)CardRules_Fusion, (void *)none, &original) != 0; }
"""
# The documented way to refuse fusions by code, drawing both kinds of random numbers for its answer.
FORBIDS = """
#include <stdlib.h>
extern s32 Rand_GetInterval(s32 divisor);
static void fusion(MemoriesModEvent *event)
{
    if (event->phase == MEMORIES_AFTER) { host->log(host, "told"); return; }
    host->log(host, "asked %d %d", rand(), (int)Rand_GetInterval(100));
    event->handled = 1;
    event->result = 0;
}
static int start(void) { return host->subscribe(host, MEMORIES_EVENT_FUSION, 0, fusion); }
"""


def code_mod(name, body):
    """A folder of mods with one code mod, built for the 32-bit game."""
    folder = OUT / f"mods-{name}" / name
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "mod.json").write_text(json.dumps({
        "id": name, "name": f"The {name} mod", "version": "1", "enabled": True, "min_api": 4, "library": name}))
    (folder / f"{name}.c").write_text(
        '#include "types.h"\n#include "game/duel_card.h"\n#include "pc/mods/modapi.h"\n'
        "static const MemoriesModHost *host;\n" + body +
        "int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)\n"
        "{ host = from; mod->api = 4; return start(); }\n")
    subprocess.run([sys.executable, str(ROOT / "tools/pc/build_mod.py"), str(folder), "--target", "i386"], check=True)
    return folder.parent


def logged(label, words):
    return (OUT / label / "run.log").read_text(errors="replace").count(words)


def code_mods(opening, plain):
    """A mod's code does not turn the helper off, and the helper makes no
    fusion of its own for it to count. `plain`: the green pixels of the same
    picks with no mod. Each mod plays the opening itself: a state is refused
    with other mods than it was saved with."""
    numbers, rules, forbids = code_mod("numbers", NUMBERS), code_mod("rules", RULES), code_mod("forbids", FORBIDS)
    run("numbers-hand", 6560, opening, mods=numbers)
    state = OUT / "numbers-hand/end.state"
    _, pixels = run("numbers", 6640, PICKS, state, mods=numbers, color="green")
    assert pixels > 100, "The helper is off with a code mod that changes no fusion"
    assert strip("numbers") == strip("picked"), "A mod that only reads a card's numbers changes what the helper shows"
    assert logged("numbers", "fusion made") == 0, "The helper's search was told to the mod as fusions"
    summoned, _ = run("numbers-summoned", 7500, SUMMON, state, mods=numbers)
    assert struct.unpack_from("<h", summoned, 0x1A7AE4)[0] == 531 and logged("numbers-summoned", "fusion made") >= 1, \
        "The mod is not told of the fusion made"
    boosts, places = code_mod("boosts", BOOSTS), code_mod("places", PLACES)
    written = OUT / "mods-written" / "written"
    written.mkdir(parents=True, exist_ok=True)
    (written / "mod.json").write_text(json.dumps({"id": "written", "name": "Written", "version": "1", "enabled": True,
                                                  "cards": [{"replace": 531, "attack": 3100}]}))
    green = {}
    for name, mods in (("boosts", boosts), ("written", written.parent), ("places", places)):
        run(f"{name}-hand", 6560, opening, mods=mods)
        _, green[name] = run(name, 6640, PICKS, OUT / f"{name}-hand/end.state", mods=mods, color="green")
        assert green[name] > 100, f"The helper is off with the {name} mod"
    assert strip("boosts") != strip("picked"), "The helper does not ask a mod for the numbers its code makes"
    assert strip("boosts") == strip("written"), "The numbers a mod's code makes are not those the helper shows"
    assert green["places"] > plain, "The helper does not say whose code may place the card otherwise"
    run("boosts-off", 6640, PICKS, OUT / "boosts-hand/end.state", mode=0, mods=boosts)
    same_duel("boosts", "boosts-off", "The record lent for the question was not given back as it was")
    run("rules-hand", 6560, opening, mods=rules)
    state = OUT / "rules-hand/end.state"
    on, pixels = run("rules", 6640, PICKS, state, mods=rules, color="green")
    run("rules-off", 6640, PICKS, state, mode=0, mods=rules)
    assert pixels == 0 and logged("rules", "asked") > 0, "The helper does not ask a mod that hooks CardRules_Fusion"
    assert logged("rules-off", "asked") == 0, "Something else asked, so the line above proves nothing"
    assert any(on[0x1A7AD8:0x1A7AD8 + 30 * 28]), "There is no duel"
    same_duel("rules", "rules-off", "Asking changed the duel")
    run("forbids-hand", 6560, opening, mods=forbids)
    state = OUT / "forbids-hand/end.state"
    _, pixels = run("forbids", 6640, PICKS, state, mods=forbids, color="green")
    run("forbids-off", 6640, PICKS, state, mode=0, mods=forbids)
    assert pixels == 0 and logged("forbids", "asked") > 0, "The helper shows a fusion the mod's event forbids"
    assert logged("forbids", "told") == 0 and logged("forbids-off", "asked") == 0, "The question was told as a fusion made"
    same_duel("forbids", "forbids-off", "A mod's answer that draws random numbers changed the duel")
    summoned, _ = run("forbids-summoned", 7500, SUMMON, state, mods=forbids)
    assert struct.unpack_from("<h", summoned, 0x1A7AE4)[0] != 531 and logged("forbids-summoned", "told") > 0, \
        "The duel itself does not follow the mod, so the helper was right to show the fusion"


def main():
    opening = json.loads((ROOT / "tests/pc/smoke/duel-hand-camera.json").read_text())["input"]
    ram, pixels = run("hand", 6560, opening)
    assert pixels > 100, "Helper did not draw in the human hand phase"
    state = OUT / "hand/end.state"
    on, pixels = run("on", 6600, state=state)
    _, hidden = run("off", 6600, state=state, mode=0)
    assert pixels > 100 and hidden == 0
    assert any(on[0x1A7AD8:0x1A7AD8 + 30 * 28]), "There is no duel"
    same_duel("on", "off", "The helper changed the duel")
    selected, pixels = run("selected", 6640, PICKS.split(",6590")[0], state)
    assert pixels > 100 and selected[0xEA039] == 1, "Target not white after one right pick"
    _, plain = run("picked", 6640, PICKS, state, color="green")
    assert plain > 100, "Target not green once the picks make it"
    _, pixels = run("wrong", 6660, WRONG, state, color="red")
    assert pixels > 100, "Target not red once the picks miss it"
    summoned, pixels = run("summoned", 7500, SUMMON, state)
    assert pixels == 0, "Helper remained visible during summoning"
    assert struct.unpack_from("<3h", summoned, 0x1A7AE4) == (531, 2100, 1700)
    _, pixels = run("viewer", 6640, "6570:1000,6576:0000", state)
    assert pixels == 0, "Helper remained visible during card inspection"

    mods = OUT / "mods"
    fixture = mods / "fusion-fixture"
    fixture.mkdir(parents=True, exist_ok=True)
    (fixture / "mod.json").write_text(json.dumps({
        "id": "fusion-fixture", "name": "Fusion helper smoke fixture", "version": "1", "enabled": True,
        "cards": [{"id": "dragon", "copy": 1, "name": "Étoile Dragon", "attack": 4200, "defense": 3100}],
        "fusions": [{"with": [395, 591], "result": "fusion-fixture:dragon:1"}]
    }, ensure_ascii=False), encoding="utf-8")
    _, pixels = run("modded", 6560, opening, mods=mods)
    assert pixels > 100
    summoned, pixels = run("modded-summoned", 7500, SUMMON, OUT / "modded/end.state", mods=mods)
    assert pixels == 0
    assert struct.unpack_from("<3h", summoned, 0x1A7AE4) == (723, 4200, 3100)
    code_mods(opening, plain)
    print(f"fusion helper: live stock/modded summons, selection, visibility and unchanged RNG/cards passed; {OUT}")


if __name__ == "__main__":
    main()
