#!/usr/bin/env python3
"""Live test of mods' own .glb scenes (built game with the OpenGL picture and user-supplied disc; notes/gpu-scenes.md).

A script mod draws walls made here, of one bright colour that nothing of the game has, in a duel with 3D Monsters' ten monsters:
behind them, before them, in the field's place and over it. The picture must have the wall whole where it stands before a monster
or a card, and the monster where the wall is behind it. VRAM must be what it is without the mod, frame by frame; where no scene is
shown (Internal 1x, the setting off, the software picture) the picture must be the game's own, too, and the game's memory what it is where one is.
With a scene on, the game's interface must be the very same pixels. Then light, cut-out and blended materials, the sky, the rim and
widescreen's sides, by the colours they have to give.
Then a state is saved with a scene on and loaded, in the same game and in another.

No window opens (SDL's offscreen driver). --gles needs a library path with OpenGL ES 3 for the executable's word size.

    python3 tools/pc/test_gpu_scenes.py [--executable PATH] [--scale 2] [--gles] [--code] [--set msaa=4 ...] [--env MEMORIES_GL_TILE_MSAA=drop ...]
"""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

from test_gpu_models import mod_target
from yfm_control import Game

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True  # nothing beside the example: the SDK takes its folder whole
sys.path.insert(0, str(ROOT / "examples/mods/lua-scene"))
from make_scene import Mesh, png, write  # noqa: E402

OUT = ROOT / "tmp/pc/gpu-scenes-test"
DECK = [1, 35, 58, 4, 9, 16, 21, 38, 70, 82] * 4
WALL = (255, 0, 255)
# Where the game draws the ten monsters and nothing of its interface, seen across: in pixels of 320 x 240.
MIDDLE = (70, 62, 250, 136)
# Parts of the interface that nothing of the field shows through: the word FIELD's box, and the frame below the hand, but for its edges.
INTERFACE = ((16, 27, 62, 44), (16, 200, 300, 238))
# Where the first card played lies, seen from above.
CARD = (6, 58, 58, 112)

SCRIPT = """
yfm.state = {} -- the model's number: a state has where it is in its row for a script with one
local scenes = {}
function frame()
    local say = yfm.files.read("say")
    if not say or say == "" or not yfm.model.field() then return end
    if say:sub(1, 6) == "twice " then -- a model of the disc's, drawn twice in each frame, before the scene and after it
        say = say:sub(7)
        if not yfm.state.twice then yfm.state.twice = assert(yfm.model.load(1)) yfm.model.play(yfm.state.twice, "attack") end
        yfm.model.draw(yfm.state.twice, { stand = true, x = 0, z = 60, scale = 900 })
    end
    if say:sub(1, 5) == "free " then -- all but those to be drawn
        for other, scene in pairs(scenes) do yfm.model.free(scene) scenes[other] = nil end
        say = say:sub(6)
    end
    for one in say:gmatch("[^;]+") do
        local name, rest = one:match("^%s*(%S+)%s*(.*)$")
        scenes[name] = scenes[name] or assert(yfm.model.load(name))
        local where = {}
        for key, value in rest:gmatch("(%w+)=(%S+)") do
            if value == "true" or value == "false" then where[key] = value == "true" else where[key] = tonumber(value) or value end
        end
        yfm.model.draw(scenes[name], where)
    end
    if yfm.state.twice then yfm.model.draw(yfm.state.twice, { stand = true, x = 60, z = -60, scale = 900 }) end
end
"""

# What is drawn: how much of the middle has to be the wall, least and most, in the picture that shows it.
CASES = {
    "nothing": ("", 0, 0),
    "behind the monsters": ("wall.glb z=420", 0.2, 0.9),
    "before the monsters": ("wall.glb z=-190", 0.99, 1),  # a wing may reach through it
    "before them, but behind=true": ("wall.glb z=-190 behind=true", 0.2, 0.9),
    "over the field": ("wall.glb z=420 over=true", 0.2, 0.9),
    "half gone": ("wall.glb z=-190 fade=128", 0, 0),
    "on the ground": ("floor.glb", 0.1, 0.8),
    "with a backdrop after it": ("wall.glb z=-190; post.glb z=300 over=true behind=true", 0.99, 1),
    "with a backdrop before it": ("post.glb z=300 over=true behind=true; wall.glb z=-190", 0.99, 1),
    "with a near backdrop before it": ("post.glb z=-250 over=true behind=true; wall.glb z=420", 0.2, 0.9),
    "beside a picture of the screen's": ("wall.glb z=-190; post.glb view=screen x=-560 scale=400 depth=300", 0.99, 1),
    "at an entry of the table": ("wall.glb z=420 scale=300 depth=20", 0, 0.1),
    "far off": ("wall.glb z=420 scale=300", 0, 0.1),
    "far off, over the field": ("wall.glb z=420 scale=300 over=true", 0, 0.1),
}


def make_code_mod(walls, executable):
    """The same wall by a mod in C."""
    folder = walls.parent / "own-scene"
    folder.mkdir()
    shutil.copy(ROOT / "tests/pc/mod_fixtures/own_scene.c", folder)
    shutil.copy(walls / "wall.glb", folder)
    (folder / "mod.json").write_text(json.dumps({"id": "own-scene", "name": "Own scene", "library": "own-scene", "enabled": True}))
    subprocess.run([sys.executable, str(ROOT / "tools/pc/build_mod.py"), str(folder), "--target", mod_target(executable)], check=True, stdout=subprocess.DEVNULL)


def flat(across, down):
    """A sheet of 12 metres with its middle at 0, where across(u, v) says."""
    mesh = Mesh()
    mesh.grid(4, 4, lambda u, v: (*across(12 * u - 6, 12 * v - 6), u, 1 - v))
    if down:
        mesh.triangles = [(a, c, b) for a, b, c in mesh.triangles]
    return mesh


def make_mod(out):
    folder = out / "user/mods/walls"
    folder.mkdir(parents=True)
    wall, floor = flat(lambda x, y: (x, y, 0), True), flat(lambda x, z: (x, 0, z), False)
    unlit = {"extensions": {"KHR_materials_unlit": {}}}

    def colour(*linear, **more):
        return {"pbrMetallicRoughness": {"baseColorFactor": list(linear)}, **more}

    half = png(64, lambda x, y: (255, 0, 255, 255 if x >= 32 else 0), True)  # its left half is not there
    files = {
        "wall": ([("wall", 0, wall, (0, 0, 0))], [colour(1, 0, 1, 1, **unlit)], []),
        "floor": ([("floor", 0, floor, (0, 0, 0))], [colour(1, 0, 1, 1, **unlit)], []),
        "post": ([("post", 0, wall, (0, 0, 0))], [colour(0, 1, 0, 1, **unlit)], []),
        "lit": ([("lit", 0, wall, (0, 0, 0))], [colour(0.2, 0.2, 0.2, 1)], []),
        "ground": ([("ground", 0, floor, (0, 0, 0))], [colour(0.2, 0.2, 0.2, 1)], []),
        "cut": ([("cut", 0, wall, (0, 0, 0))], [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}, "alphaMode": "MASK", **unlit}], [("half", half)]),
        # The nearer first in the file: it has to be drawn last.
        "glass": ([("near", 0, wall, (0, 0, 1.9)), ("far", 1, flat(lambda x, y: (x, y, 0), True), (0, 0, -3))],
                  [colour(1, 0, 0, 0.5, alphaMode="BLEND", **unlit), colour(0, 1, 0, 0.5, alphaMode="BLEND", **unlit)], []),
    }
    for name, (objects, materials, images) in files.items():
        write(folder / f"{name}.glb", objects, materials, images)
    (folder / "main.lua").write_text(SCRIPT)
    (folder / "say").write_text("")
    (folder / "mod.json").write_text(json.dumps({"id": "walls", "name": "Walls", "script": "main.lua", "enabled": True}))
    return folder


class Picture:
    """A shot, in pixels of 320 x 240 from the left of the game's own picture; a widescreen one goes on at both sides."""

    def __init__(self, path):
        data = Path(path).read_bytes()
        head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
        self.w, self.h, self.data = int(head[1]), int(head[2]), data[head.end():]
        self.aside = (self.w - self.h * 4 // 3) // 2

    def row(self, x1, x2, y):
        """The pixels' bytes from x1 to x2, y in the shot's own."""
        at = [(y * self.w + self.aside + x * self.h // 240) * 3 for x in (x1, x2)]
        return self.data[at[0]:at[1]]

    def rows(self, box):
        return [self.row(box[0], box[2], y) for y in range(box[1] * self.h // 240, box[3] * self.h // 240)]

    def at(self, x, y):
        return tuple(self.row(x, x + 1, y * self.h // 240)[:3])


def share(picture, where=MIDDLE, colour=WALL):
    """How much of the middle, or of another part, is the wall's colour, or another."""
    found = all_ = 0
    for row in Picture(picture).rows(where)[::2]:
        found += sum(row[i:i + 3] == bytes(colour) for i in range(0, len(row), 6))
        all_ += len(range(0, len(row), 6))
    return found / all_


class Run:
    def __init__(self, arguments, name, settings, monsters=True, mod=True, code=False, extra=None):
        self.out = OUT / name
        shutil.rmtree(self.out, ignore_errors=True)
        self.folder = make_mod(self.out)
        if code:
            make_code_mod(self.folder, arguments.executable)
        env = {"SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "MEMORIES_TRACE": "frames,mods", "MEMORIES_DUMP_PICTURE": "1",
               **dict(item.split("=", 1) for item in arguments.env), **(extra or {})}
        if arguments.gles:
            env["MEMORIES_GLES"] = "1"
        if monsters:
            env["MEMORIES_MOD_3D_MONSTERS_TEST"] = "1"
        self.game = Game(arguments.executable, out=self.out, env=env, headless=False, timeout=300, settings={
            "menu_scale": 1, "touch_controls": 0, "internal_scale": arguments.scale, "gpu_models": 1, "mod.3d-monsters": int(monsters), "mod.walls": int(mod), "mod.own-scene": int(code),
            **dict(item.split("=", 1) for item in arguments.set), **settings})

    def __enter__(self):
        self.game.__enter__()
        self.game.goto("duel", opponent=1, deck=DECK)
        self.game.duel_ready()
        self.game.wait_turn(("hand",))
        self.game.step(40)
        return self

    def __exit__(self, *error):
        return self.game.__exit__(*error)

    def say(self, words, frames=4):
        (self.folder / "say").write_text(words)
        self.game.step(frames)

    def log(self):
        return (self.out / "game.log").read_text(errors="replace")


def cases(arguments, name, settings, mod=True, monsters=True, extra=None):
    """The hash and the picture of each case, and the log."""
    seen = {}
    with Run(arguments, name, settings, mod=mod, monsters=monsters, extra=extra) as run:
        for number, (case, (words, _, _)) in enumerate(CASES.items()):
            run.say(words)
            # The first picture of a scene, too, and the first without it: neither may have both fields, or none.
            seen[case] = run.game.hash(), run.game.shot(f"{number}.ppm")
        run.say(CASES["before the monsters"][0], 260)  # for the log's line of 120
        memory = None if monsters else bytes(run.game.peek(0x80010000, 0x1D0000))
    return seen, memory, run.log()


def the_rest(arguments, expect, frame):
    """Where no scene is shown, a lost context, scenes let go, states, and a mod in C."""
    # Not shown: the game's own field, and nothing of it in the log.
    for name, settings, extra in (("off", {"gpu_models": 0}, {}), ("low", {"internal_scale": 1}, {}), ("software", {"internal_scale": 2}, {"MEMORIES_GL_PICTURE": "0"})):
        plain, _, _ = cases(arguments, name + "-without", settings, mod=False, extra=extra)
        hidden, _, log = cases(arguments, name, settings, extra=extra)
        expect(all(hidden[c][0] == plain[c][0] and hidden[c][1].read_bytes() == plain[c][1].read_bytes() for c in CASES),
               f"{name}: the picture is not the game's own")
        expect("mods' scenes" not in log, f"{name}: something of a scene was made")

    # The game's memory, up to the sound driver's, which goes by the clock: the same whether the picture shows it or not. But for
    # the duel's board in the last two frames, a marker when the GPU draws it (notes/gpu-models.md): its table, the fourth of
    # each of gGraphics_aFrameBuffers, and packets, in gGraphics_abPacketBuffers. What leads to a scene lies in the other tables.
    frames = {at for half in (0, 0x5160) for at in range(0x8009F5B8 + half, 0x8009F5B8 + half + 0x400 * 4)}
    frames.update(range(0x800A5768, 0x800A5768 + 2 * 140000))
    _, one, _ = cases(arguments, "memory-shown", {}, monsters=False)
    _, other, _ = cases(arguments, "memory-off", {"gpu_models": 0}, monsters=False)
    apart = [0x80010000 + i for i, (a, b) in enumerate(zip(one, other)) if a != b and 0x80010000 + i not in frames]
    expect(not apart, f"the game's memory knows: {len(apart)} bytes differ, {[hex(a) for a in apart[:40]]}")

    if arguments.gles:  # as a phone's app that comes back from the background
        with Run(arguments, "lost", {}, extra={"MEMORIES_TEST_GL_RESET": str(frame + 40)}) as run:
            run.say(CASES["before the monsters"][0], 120)
            uploads = len(re.findall(r"mods' scenes: \d+ triangles and \d+ images uploaded", run.log()))
            expect(uploads == 2 and share(run.game.shot("lost.ppm")) >= 0.99, f"after a lost context: {uploads} uploads, and the wall is not whole")

    # One scene for another as the game runs, let go and loaded again, up to one whose vertices 16 bits cannot number.
    with Run(arguments, "changed", {}) as run:
        fine = Mesh()
        fine.grid(299, 299, lambda u, v: (12 * u - 6, 12 * v - 6, 0, u, v))
        fine.triangles = [(a, c, b) for a, b, c in fine.triangles]
        write(run.folder / "fine.glb", [("fine", 0, fine, (0, 0, 0))], [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0, 1, 1]},
                                                                        "extensions": {"KHR_materials_unlit": {}}}], [])
        for number, name in enumerate(("wall", "fine", "wall", "fine", "floor", "wall")):
            run.say(f"free {name}.glb z=-190", 4)
            part = share(run.game.shot(f"{number}-{name}.ppm"))
            expect(name == "floor" or part >= 0.99, f"scene {number}, {name}.glb in the last one's place: {part:.1%} of the middle is the wall")
        expect("script error" not in run.log(), "the script ended as it changed scenes")

    # A model that is drawn twice in a frame goes on after a load as it would have, and a scene drawn between the two changes nothing.
    moves = []
    for name, scene in (("twice-alone", "wall.glb scale=0"), ("twice-with", "wall.glb z=420")):
        with Run(arguments, name, {}, monsters=False) as run:
            run.say("twice " + scene, 20)
            state = run.game.save("twice.state")
            seen = []
            for again in range(2):
                for _ in range(17):
                    run.game.step(1)
                    seen.append(run.game.hash())
                run.game.load(state)
            before, after = seen[1:17], seen[17:33]  # a load plays one frame itself
            expect(before == after and len(set(before)) > 8, f"{name}: the model does not go on after a load as it did: {[a == b for a, b in zip(before, after)]}")
            expect("script error" not in run.log(), f"{name}: the script ended")
            moves.append(seen)
    expect(moves[0] == moves[1], "a scene drawn between two drawings of a model changes the model")

    # A state, in the same game and in another.
    with Run(arguments, "state", {}) as run:
        run.say(CASES["before the monsters"][0], 8)
        state = run.game.save("scene.state")
        run.say("", 8)
        expect(share(run.game.shot("gone.ppm")) == 0, "the wall stays when it is not drawn any more")
        run.say(CASES["before the monsters"][0], 1)
        run.game.load(state)
        run.game.step(2)
        expect(share(run.game.shot("loaded.ppm")) >= 0.99, "the scene is not there after a load")
    with Run(arguments, "state-again", {}) as run:
        run.say(CASES["before the monsters"][0], 0)
        run.game.load(state)
        run.game.step(2)
        expect(share(run.game.shot("loaded.ppm")) >= 0.99, "the scene is not there after a load in another game")

    if arguments.code:
        with Run(arguments, "code", {}, mod=False, code=True) as run:
            expect(share(run.game.shot("code.ppm")) >= 0.99, "the wall of the mod in C is not there")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--executable", type=Path, default=ROOT / "tmp/pc/game32/memories-pc")
    parser.add_argument("--scale", type=int, default=2)
    parser.add_argument("--gles", action="store_true")
    parser.add_argument("--set", nargs="*", default=[], metavar="KEY=VALUE", help="settings for all, as msaa=4")
    parser.add_argument("--env", nargs="*", default=[], metavar="NAME=VALUE", help="variables for all, as MEMORIES_GL_TILE_MSAA=drop (yfm_control lets none of its own through)")
    parser.add_argument("--code", action="store_true", help="a mod in C, too (it takes build_mod.py's compiler)")
    parser.add_argument("--quick", action="store_true", help="the pictures and VRAM only: no memory, no states, nothing of where it is not shown")
    arguments = parser.parse_args()
    problems = []

    def expect(what, text):
        if not what:
            problems.append(text)
            print("WRONG:", text, flush=True)

    without, _, log = cases(arguments, "without", {}, mod=False)
    expect("mods' scenes" not in log, "without a scene something of one was made")
    shown, _, log = cases(arguments, "shown", {})
    for case, (_, least, most) in CASES.items():
        part = share(shown[case][1])
        print(f"{case}: {part:.1%} of the middle is the wall", flush=True)
        expect(least <= part <= most, f"{case}: {part:.1%} of the middle is the wall, not {least:.0%} to {most:.0%}")
        expect(shown[case][0] == without[case][0], f"{case}: VRAM is not what it is without the mod")
    for case in CASES:
        for box in INTERFACE:
            apart = sum(a != b for a, b in zip(Picture(shown[case][1]).rows(box), Picture(without[case][1]).rows(box)))
            expect(not apart, f"{case}: {apart} rows of the interface are not what they are without the scene, in {box}")
    empty, field = (share(shown[case][1], colour=(0, 0, 0)) for case in ("far off", "far off, over the field"))
    expect(empty > field + 0.2, f"the game's field is not left out: {empty:.1%} of the middle is empty, and {field:.1%} with the field")
    kept = share(shown["at an entry of the table"][1], colour=(0, 0, 0))
    expect(abs(kept - empty) < 0.05, f"at an entry of the table the monsters are not there: {kept:.1%} of the middle is empty, and {empty:.1%} else")
    expect(shown["nothing"][1].read_bytes() == without["nothing"][1].read_bytes(), "a mod with nothing drawn changes the picture")
    drawn = [tuple(map(int, found)) for found in re.findall(r"mods' scenes over 120 replays: (\d+) drawn, .*? (\d+) runs tested, (\d+) apart", log)]
    expect(drawn and drawn[-1][0] >= 118, f"the log has {drawn} for the scenes drawn, tested and apart")
    expect(sum(d[1] for d in drawn) > 0 and not sum(d[2] for d in drawn), f"runs were not tested against the scene: {drawn}")
    expect("not shown for now" not in log and "script error" not in log, "the log has an error")

    # What the materials, the light, the sky and the rim come to: grey 0.2 is 123.5 on the screen, light falls on what faces up
    # by 0.98, what faces the player by 0.69, and what faces the player's left by 0.42 (gl_scene.inc).
    with Run(arguments, "looks", {}, monsters=False) as run:
        def look(name, words):
            run.say(words, 6)
            return Picture(run.game.shot(name + ".ppm"))

        def near(what, colour, wanted, by=3):
            expect(all(abs(a - b) <= by for a, b in zip(colour, wanted)), f"{what} is {colour}, not {wanted}")

        near("a wall in the light", look("lit", "lit.glb z=-150").at(160, 100), (85, 85, 85))
        near("the same with light off", look("unlit", "lit.glb z=-150 light=false").at(160, 100), (124, 124, 124))
        near("one turned to the left", look("turned", "lit.glb z=-150 yaw=512").at(160, 100), (52, 52, 52))
        near("the ground in the light", look("ground", "ground.glb").at(160, 130), (121, 121, 121))
        near("two panes of glass, the farther first", look("glass", "glass.glb").at(160, 100), (128, 64, 0))
        cut = look("cut", "cut.glb z=-150")
        near("a cut-out's hole", cut.at(100, 100), (0, 0, 0), 0)
        near("beside it", cut.at(220, 100), WALL, 0)
        sky = look("sky", "post.glb y=2000 sky=255")
        near("the sky", sky.at(160, 100), (0, 0, 255), 1)
        rim = look("rim", "floor.glb edge=100 sky=65280")
        middle, far = rim.at(160, 125), rim.at(160, 75)
        expect(middle[0] > far[0] + 40 and far[1] > middle[1] + 40, f"the rim does not fade into the sky: {middle} in the middle, {far} at the far end")

    # Widescreen's sides, which are drawn in a picture of their own.
    with Run(arguments, "wide", {"aspect": 2}, monsters=False) as run:
        run.say(CASES["before the monsters"][0], 8)
        path = run.game.shot("wide.ppm")
        aside = Picture(path).aside * 240 // Picture(path).h
        expect(aside > 40, f"the picture is not widened: {aside} at each side")
        for box in ((2 - aside, 62, 0, 136), MIDDLE, (320, 62, 318 + aside, 136)):
            expect(share(path, box) >= 0.99, f"widescreen: {share(path, box):.1%} of {box} is the wall")
        frame = run.game.frame

    # A card, seen from above: a flat picture of the game's, and its cursor. The ground is under them.
    with Run(arguments, "above", {}, monsters=False) as run:
        run.say(CASES["on the ground"][0], 8)
        run.game.play_card(0, face_up=True)
        run.game.wait_turn(("field",))
        run.game.step(20)
        above = run.game.shot("above.ppm")
        expect(share(above) >= 0.9 and share(above, CARD) <= 0.3, f"from above {share(above):.1%} is the ground, and {share(above, CARD):.1%} where the card lies")
        # Seen across, the cards of both sides: polygons, and their shadows, the wall before them and behind them.
        run.game.end_turn()
        run.say(CASES["behind the monsters"][0], 8)
        cards = share(run.game.shot("cards.ppm"))
        run.say(CASES["before the monsters"][0], 8)
        hidden = share(run.game.shot("cards-hidden.ppm"))
        run.say(CASES["on the ground"][0], 8)
        rows = Picture(run.game.shot("shadows.ppm")).rows(MIDDLE)
        shaded = sum(r == b and not g and 16 < r < 250 for row in rows for r, g, b in zip(row[::3], row[1::3], row[2::3]))
        expect(shaded > 100, f"the cards' shadows are not on the ground: {shaded} pixels of it are darker")
        expect(0.5 < cards < 0.995 and hidden == 1, f"cards before the wall: {cards:.2%} of the middle is the wall; behind it: {hidden:.2%}")

    if not arguments.quick:
        the_rest(arguments, expect, frame)
    print("gpu scenes:", f"{len(problems)} wrong" if problems else "ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
