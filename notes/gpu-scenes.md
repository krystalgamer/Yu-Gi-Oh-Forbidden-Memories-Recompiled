# A mod's own big scenes (.glb)

One glTF binary file of a mod's, of hundreds of thousands of triangles, drawn by the GPU
with a depth for every pixel: a field of the modder's own, or a thing on it. And a monster, with bones and clips
("Monsters", below).
What a modder writes is in `notes/modding.md`, "A scene of your own"; a C mod's
calls are `ModelService_LoadScene` and its neighbours in
`src/pc/models/model_service.h`. `examples/mods/lua-scene` is a whole one.

- `src/pc/models/glb.{h,c}`: the file, checked, into a flat scene.
- `src/pc/render/gpu_scene.{h,c}`: who has which, a frame's poses, the markers.
- `src/pc/render/gl_scene.inc`: OpenGL.
- `src/pc/models/model_service.c`: `ModelService_DrawScene` and the frame's end.

## The game's side never knows who draws

A scene drawn in a frame is a few markers of 16 bytes in the frame's tables:
always the same words, with the same move of the packet cursor, whether the
picture shows it or not. The game's field is sorted as ever and rastered into
VRAM; the OpenGL picture alone leaves it out, between two markers, and only when
it does draw the scene. So VRAM, the game's memory, a state and a replay are the
same at 1x, with the software picture, on a system or with a setting that shows
none, and there the player sees the game's field with nothing for the script to
do.

The markers (command 0, 0xD3, two words whose top byte is 0: NOPs to whoever
does not know them) are written once a frame, after every mod's `frame()`
(`Mods_ModelsFrame`), so it does not matter which mod draws first:

| marker | where | what it does |
|---|---|---|
| `LEAVE` | first in the field's table (3) | what follows is not drawn, if the scene is |
| `LEFT` | first in the 3D scene's table (2) | the field ends here |
| `DRAW n` | after it, backdrops first, or where the pose says | the frame's scene `n`; after it, things lie on its ground |
| `DEPTH e` | first in each entry of table 2 that has something | what follows is as far as entry `e` |
| `END` | first in the interface's table (1) | nothing is tested any more |

A pose is found by the game's own count of frames and its index in the frame,
in a ring of 128. A marker in a state that is loaded draws nothing when its pose
is gone: for a frame the game's field is there.

## Depth

On the picture's own framebuffer, so that everything stays one render pass: made
with the first scene and freed with the last, invalidated as a flush binds the
target, cleared where the scenes are drawn, and invalidated again at the end, so
that a tile GPU neither loads nor stores it. (Where anti-aliasing's samples live in the tiles a pass that
ends in the middle of a list takes the depths with it, and they are drawn again,
`scene_go_on`.) Not cleared whole: the target is all
of VRAM at the scale, and a clear has the GPU go through every tile of it. A
flush in the middle of a list keeps it. A widescreen target has its own. A scene
with `behind` is drawn before the others, and its depths are cleared after it. One
of another camera (`view = "screen"`) has the buffer to itself, and the depths of
those before it are drawn again if anything is still to be tested by them.
The depth goes from 32 to 65,536 units, in 24 bits.

It is as large as the picture it belongs to: 4096x2048 at 4x, 32 MB; times the
samples of anti-aliasing, 128 MB at 4x with 4; 128 MB at 8x; and a smaller one for
each widescreen target. A phone may end an app that takes too much rather than
give an error, so there is a limit (`SCENE_DEPTH_MOST`): 64 MB on OpenGL ES, 512 on
a desktop. Past it the depth has 16 bits, half the memory, and past that too the
scene is not shown. Where anti-aliasing's samples stay in the tiles the picture has no buffer of
samples, which was as large, so there the limit is 128: 24 bits at 4x with 4 samples, which is also what a
Mali gives for 2. The driver may keep one sample a pixel in memory, 32 MB, or all; it does not say. If it has no room, 16
bits are tried.

The scene writes it; the game's 3D is tested and does not write, and keeps the
table's order among itself:

- a model the GPU draws, by each corner's depth, 12 units nearer (`scene_depth`
  in its vertex shader, 0 without a scene);
- the shadows, which are all in the farthest entry, by the depth of the ground,
  y 0, moved 8 up (`ground` in the picture's vertex shader, 0 for all else);
- everything else, cards, models made of polygons, effects, quads, by its
  entry: a card's is a sixteenth of its distance, and so is that of a model's
  whole run. One depth for a run is `glDepthRange`, so no shader knows of it. A
  card lies 24 units over the ground, more than it is deep on the screen;
- nothing from entry 0x400 on: the game's flat pictures are around 0x800, which
  is a layer and no distance. The cards seen from above are such pictures, and
  so is the cursor: they lie over the scene.

What is wrong with that: an effect's beam, or a card in the air, is as far
everywhere as its entry says. `over` has no depth of the game's field: a part of
the scene that is below the board's top is seen through it.

## Light, fades, the edge

The scene's colours are multiplied by how bright the game has its field: slot
2's ambient light (`Model_DrawSlot`), by which it hides, brings up and darkens
it, and which an attack's effects change. While the field is still drawn as wires
at the start of a duel, the scene comes in over it. A scene that is not whole
(`fade`) is drawn twice, its depths first, so that only its nearest surfaces are
seen through; and the game's field stays under it.

A scene wide and flat (more than 600 units from its middle to its side, and less
than half of that high) fades into the horizon's colour over the last quarter of
its reach, else its end would be a line against the sky.

## The file

The format is glTF 2.0; what is taken, left out and refused is at the top of
`glb.h`. The file comes from anyone, so `Glb_Read` holds it to its limits before
it asks for memory, counts what the nodes show before it is made, and bounds the
work, too, with one budget (`WORK_MOST`): what is gone through of the file's
numbers, objects and images counts each time, so nothing long can be gone to over
and over. Every accessor and index is
checked against what it reads. It has a JSON reader of its own: `json.c` takes
whole numbers only, which the manifests' signature relies on. Colours are linear
in the format and are turned into the screen's, as the picture multiplies there.

## Monsters

A mod's model with a `glb` (`notes/modding.md`, "Models of any size"): the same file, reader and pictures, with its skeleton and
clips (`Glb_ReadMoving`), over a battle model, its *body*.

- `src/pc/models/skins.{h,c}`: which model has which file, the clip and the place in a frame, what is kept in memory.
- `src/pc/cards/battle_models.c` (`skin_run`) and `src/pc/models/model_service.c` (`sort`): the body between its markers.
- `src/pc/render/gpu_scene.c` (`GpuScene_Wrap`, `GpuScene_SkinPose`), `gl_scene.inc`: the markers, the poses, the bones.

**The body is sorted as one run**, farthest first, at one entry of the game's table: the middle one of its packets in the battle, its nearest on the field, as
the service does with every model. The entries among which it stood before are left out, so what is drawn between two of its parts is before or after all of it.
That is so for a model with a skin only, on every machine. Its shadow (the farthest entry) and the effects of an attack on the field are outside the run.
Before the run is the marker `SKIN i`, the frame's `i`-th; after it `SKINNED`. The picture draws the skin at the first, and takes nothing of what
follows until the second (`scene_hiding`); if it has no pose for the marker, or cannot draw it, it does neither, and the body is seen. Its polygons are always made by the CPU (some 800
for most of the disc's), never as a marker of `gpu_model.h`: so there is one list for all machines.

**A skin's bones** are a texture of numbers, 512 across and two rows a skin, put there once a flush. The vertex shader reads up to four for each corner. What an object of the
file hangs on without a skeleton, a horn on a head, is held by one bone, its node; what no clip moves is baked, by one bone for all.

**The clip** goes by the slot's row and how far it is in it (`Shown`, `move`), the rest's by the game's own count of VBlanks (`gMain_dwFrameCounter`): a frame that is late
is as much further, and as a state and a replay have that count in them, the rest is where it was after a jump. Nothing of the skin is in the game's memory. After a state is
loaded only the crossing from one row's clip to the next and the easing after the body may differ for a few frames from the run it was saved in.

**Before the first is seen** its programs are made with the first picture, if a mod has such a model, and tried: a triangle held by a bone has to come out
where the bone has it, or none is shown in that session. A monster's corners and images go up as the battle loads it, one a frame, and not as it is first drawn
(`skins_ahead`). Until then a Galaxy A22 took 246 ms for the frame in which the first came after an install, and 50 to 63 ms later on.

**On that phone**, against the disc's card 9, 33 seconds at the game's own 30 frames a second: at Internal 2x 0 VBlanks missed with the disc's monster, 0 with 14,000 triangles,
1 with 50,000 and 2 with 200,000; at 4x 39 with 14,000 and 37 with 50,000, where a battle of the disc's misses about as many. All threads together took 83% of a core with the
disc's and 87 to 88% with the .glb; working out a pose takes 0.04 ms.

**The log** says at the start which model has a file, and when it is wanted "... is shown", or that its body stands in and why; each once until it changes.

**In the depth buffer** with the scenes, if there is one, and by itself in a battle; nothing after it is tested by it: effects lie over it or under it by the
table's order. A fade is drawn twice as a scene's is, its depths first.

**It is fitted** to the body as its record has it, not as it happens to be seen: `ModelCheck_Rest` puts the parts where the first key of row 1 has them and takes what the polygons cover
(a part's own place says little: 100 of the disc's 621 would be less than three quarters as high by those, six next to nothing). Once a session, as the model is loaded, or as a state brings it.
`tools/pc/test_skin_bodies.py` holds it against the packets of all 621.

**One that cannot be read** (a file that is broken, or of a kind that is not taken) is a model with a skin all the same: `Skins_Has` goes by the manifest, so the body is sorted as one run
and a script's `yfm.model.load` finds it on every machine alike, whether that one can read the file or not.

Memory: the skins drawn last are kept, 2 GB of them (448 MB in a 32-bit game), a sixth of the machine's memory and 48 at most; one that finds no room is asked for again when a model is loaded next, by its size alone
(`Glb_Count` tells it from the file's head and its images' first bytes, as the game starts), so a file is not read to be let go again, and none goes for one that would not fit then. The mods' own scenes have
the same rule, up to 1 GB (384 MB). The file is read as its model is
loaded, on the game's thread.

Tests: `tests/pc/skins_test.c`, `tests/pc/glb_test.c` (bones, clips and files changed at random), `tests/pc/model_service_test.c`, `tools/pc/test_skins.py` (with a disc).

## Is it shown

`GpuScene_SetPicture`, at each replay: OpenGL, Internal 2x and up, Video > 3D
models on the GPU (off on macOS at first, as the models are); so not with Video > Original
console look. An OpenGL error, or no
room for the depth buffer or a scene, turns scenes off until there is another
context or scale, three times at the most; the log says why, and so does
`yfm.model.shown()`. A lost context (a phone's app in the background) forgets
the GPU's side, and the next replay puts it there again from the scene in
memory.

## What it costs

On a Galaxy A22 (Mali-G52), ten monsters on the field, Internal 4x:

| | without a scene | with one |
|---|---|---|
| 16,000, 65,000 and 108,000 triangles | 13.1 ms game and present, 60 frames a second | 13.3 to 13.4 ms, 60 |
| 2x anti-aliasing | 21.4 frames a second | 22.6 |
| HD packs | 44 to 50 frames a second | 60 (the game's field has a pack's images, the scene has not) |

With anti-aliasing it was 15 while the depth was cleared whole. That it is slow
with or without a scene is the picture's own: a multisampled renderbuffer of all
of VRAM that a blit resolved, so every sample went out to memory and back. Those numbers
are from before the samples stayed in the tiles, the depth's with the picture's
(`notes/pc-build.md`, "Anti-aliasing on a phone").

## Looking at it

`MEMORIES_TRACE=frames`: per 120 replays the scenes drawn, their triangles and
calls, and how many runs were tested against them; `apart` are those that should
have been and could not, 0 as a rule.

Tests: `tests/pc/glb_test.c` (the reader, and files changed at random: `glb_test
ROUNDS SEED` does more), `tests/pc/gpu_scene_test.c` (the markers),
`tests/pc/model_service_test.c`, `tests/pc/lua_model_test.c`,
`tools/pc/test_gpu_scenes.py` (the game with a disc). `make_scene.py` of the
example makes a scene of any size to measure with.

That a marker in the ordering table is what the replay draws in place comes from
pull request #636 (Syzzle07).
