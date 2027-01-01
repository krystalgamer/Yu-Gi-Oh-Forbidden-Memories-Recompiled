# Models drawn by the GPU

Video > 3D models on the GPU (`gpu_models`, `MEMORIES_GPU_MODELS`): on by
default, off on macOS until it has been tried there. With it, the models the
model service draws for mods (`notes/model-service.md`: 3D Monsters', a
script's), and the game's own ("The game's own", below: the monsters of its battles and
the Library, and the ground, which is the campaign map, the arena and the duel's board),
are drawn by the GPU at Internal 2x and up. Off, they are what the
console would draw: polygons, made and rastered on the CPU. The picture is the
same; the setting is for whoever wants the original way, or has a driver that
gets it wrong. Nothing of a mod changes.

Code: `src/pc/render/gpu_model.{h,c}` (the mesh, the pose, the marker and its
polygons) and `src/pc/render/gl_models.inc` (OpenGL).

- **Mesh.** Taken in host memory the first time the game's polygon drivers go
  through a model after it is loaded; that drawing is as ever. It is the
  service's place's until another model is loaded there.
- **Pose.** From then on the drivers make no polygons. What the GTE would do to
  the corners is done natively, block by block: which polygons are kept, their
  table entry, their bytes. So the packet cursor, a model's measured bounds, the
  room it is said to take and which is left out of a full frame are what they
  were. The colours, the texels and the pixels are the GPU's.
- **Marker.** A packet of five words in the ordering table (command 0, 0xD2, as
  `gl_mesh.h`'s 0xD1): a pose's number and a stretch of its polygons in the
  table's order. A model has one, or as many as an attack's effects part its
  polygons in. It lies where the stretch's first polygon would, and the rest of
  their room stays free, so a save state is written with the polygons
  themselves (`GpuModel_InPackets`), and put back as it was after: no list in a state has a marker (words of one can be
  left in a buffer already drawn, where nothing leads). Most attacks'
  effects lie nearer than all of the model; of cards 1 to 40, those of 11 lie
  among its polygons (card 37's part it in up to seven or so).
- **OpenGL.** The stretch is a run of the picture's own pass, drawn in the
  table's order from an index list made each frame: no depth buffer, no picture
  of its own. Fades, tints and blending therefore go polygon by polygon, as they
  always did. The vertex shader is RTPS and NCCS in 32-bit whole numbers. The
  fragment shader is `fragment_source` compiled with `MODEL`: xBR,
  anti-aliasing, precise geometry and widescreen are the picture's. With
  *Textures and positions* the corners' exact places are worked out in the
  shader (`place`, the sum of `Pgxp_Exactly` in `pc/compat/pgxp.h`), and the pose
  has its *edges*: polygons the drivers leave out that face us exactly
  (notes/pc-build.md, "Steady corners"). They are the picture's alone, no part of
  the marker's stretch, of its bytes or of what is made polygons. Run
  `tools/pc/test_gpu_models.py --set pgxp=2` too after a change to either side.
- **Is this driver up to it?** Nothing else would tell of one that is not. So
  once a context, with the first picture at 2x or more, a sample is drawn
  (`models_try`): every number the vertex shader makes of a made-up mesh is read
  back and compared with the CPU's, then a triangle is drawn by the real program
  and its pixel looked at. If that comes out wrong, models are polygons for the
  rest of the session and the setting says "not with this graphics driver". If
  an OpenGL error comes of it, or of drawing models later (looked for round the
  models' own calls in one flush of 120 that have some), it may be a moment's
  lack of memory: they are polygons until there is another context or scale,
  three times at the most, and the setting says "off for now: a graphics error".
  The log says why.
- **VRAM.** The software GPU holds a marker as one primitive (the deferred
  raster), sampling the frozen copy of its bank. If something reads VRAM it
  rasters the drivers' polygons, word for word. A bank is compared with its
  copies only when the service has written it (`SoftGpu_BankWritten`).

## The game's own

The monster of the game's slot 0 or 1 is taken and posed by the same drivers, in
`BattleModels_BeginSort` and `EndSort` (`src/pc/cards/battle_models.c`), as
`GPU_MODEL_SLOT(slot)`: in the 3D battles, the Library's model view, Exodia, wherever
`Model_DrawSlot` draws it into table 2. A mod's too, of a record's size or bigger. And so is
the ground, slot 2's model, in table 3: the campaign map (1,351 polygons, some 1,020 of them
seen, 50 pages with palettes), the duel's board (142 and 15) and each terrain's arena
(some 350 to 450).
The credits' monsters are drawn as lines, by drivers of their own: refused, and as ever.
What is different from a mod's model on the field:

- **Textures from VRAM.** Its bank is 0, and nothing stamps its packets, so the
  words beside a polygon's third texel stay the record's. The mesh keeps what it
  reads: each page, palette and window with the texels spanned
  (`GpuModelReads`, 64 at the most). The software GPU holds the marker by
  those as it holds a polygon by its own (`model_rects`): a load over them goes
  into the undo log or has it rastered first. The OpenGL picture draws it from its
  copy of VRAM, by a plain program of its own where one will do.
- **A table that others use.** Two monsters, their shadows and the attacks go into it, a
  pose with nothing in it at first. It *waits* (`GpuModel_LinkLater`) with what headed
  each entry when its first polygon came there. As the list is about to be drawn
  (`GpuModel_LinkNow`, in `DrawOTag`) each entry's polygons go right before that, the
  last pose's first, so what was sorted before, between and after them lies as it
  would. Then markers of one pose with nothing between them become one. A battle has
  some 10 a monster, 60 to 170 in the worst list. Past 160 (`GpuModel_Pieces`) that list
  is drawn as it is, and the drivers have the monsters for the next 60 frames.
- **Edges** (`PgxpEdge`: with Precise geometry, polygons that only the picture has) keep
  their place too. A pose's own that lies alone between other things has a marker of no polygons
  (`GpuModel_EdgesAlone`); one of what is polygons still, that came after the pose, is moved
  onto its marker (`Pgxp_EdgesOnto`), or it would lie under the monster.
- **What is looked up by its screen word** with Precise geometry (an attack's light: `Pgxp_Find`)
  may meet a corner of a monster, so a pose of the game's own enters its corners there as the
  GTE does, each once (`enter_corners`, `Pgxp_Place`). A mod's model on the field does not.
- **Fog.** The map and the board have drivers of their own (`sorted_entry_render.c`), which light
  a corner and then fade it to the far colour by its own depth cue (NCDS). They give their
  blocks (`Model_FogBlock`, `GpuModel_FogBlock`) like the others, and the vertex shader does
  that sum too, behind a bit of the vertex: no program more. They look at no error of a quad's
  fourth corner and find the entry by a mean of their own; the slot's tint is nothing to them.
  The arena's drivers are the ordinary ones, its light is kept (mode 0).
- **Tables.** Table 3 has 1,024 entries on the map and the board and 64 in a battle; table 2 has
  4,096 (`GpuModel_Table`). Poses wait and are put in table by table. The map and the board are
  one marker, the arena a few.
- **The first entry.** What entry 0 leads to is known only once the tables are joined (`GsSortOt`).
  Polygons that are the first there have an empty packet in their place from the start, which
  the join links like any, and which becomes the marker. The arena's floor is there as the
  camera comes near.
- **Past the table's end.** With a mod's model in the battle the drivers sort into a copy
  of all the depths there are (`BattleModels_Deep`), what is past the 4096th entry going
  in front of the last. The pose does the same. Without that copy, a polygon past the
  end has the drivers do the model in that frame (`undone`), and so has a fog quad whose fourth
  corner has no place, with Precise geometry. The mesh stays. Such frames are common: whenever the camera is
  so close that a corner leaves the console's range of 1,024 pixels, as it goes down into a place of the map
  (the Vast Shrine) or with the Hand camera mod near the board. By then some blocks are posed already, so
  `undo` makes their polygons with all that the drivers would have left: the packets, their corners' exact
  places (`store_places`) and the edges. With whole pixels beside the drivers' exact ones the board
  had gaps.
- **Bigger mods' models** are read from their own arena, and with pages of their own
  sample their slot's bank, whose copy of VRAM is written only where it changed.
- **The game's memory.** The shared-vertex pre-pass runs as ever, since its
  results lie in the model's own memory. A state saved in the frame has the
  polygons, in the table entry by entry as the drivers link them (`put_waiting`), and
  the table is as it was after. Only the packets of frames already drawn are not there.
- **Looked at each time.** Nobody says when its records are written, so they are
  read again before each drawing (`GPU_MODEL_WAS_WRITTEN`). A model that is not what its
  mesh is, in its records or in the drivers it has, is taken anew, 16 times a load;
  after that the drivers have it.
- **Lights kept from before** (mode 0, how a battle draws its monsters): the pose
  copies the slot's kept lights, and the vertex shader takes them instead of its
  own sum. They go to the GPU again only when they change. The Library lights
  its monster each frame (mode 4).

Polygons, besides the cases below: a model with
16-bit textures, with more than 64 of those pages and palettes, a tint that
subtracts or draws each polygon twice, or the parts that a tint draws again. Of the ground:
while the board opens in sorted order, partly as lines (`gModel_dwFogDrawFlags`), and a mod's
field that has its centre the right way round (`Fields_UnmirrorCentre`). A C mod that
walks table 2 or 3 between the drawing and `DrawOTag` finds nothing of the model there, and one
that walks the list a marker.

**Off and on are the same picture** for the game's own models, with Precise geometry too, in
every frame (a mod's model on the field is not: attack 14 in the test). But for two cases:
with 4x anti-aliasing in the tiles 1 to 3 pixels of 307,200 are others in most pictures of a battle with an
arena. And with Precise geometry on *Textures*, a polygon of the map or the board that has two corners on
one pixel: its drivers' corners get their depths by the screen word (`Pgxp_AddPrim`), which is
then no one's, and it is drawn without. The vertex shader knows them, so the picture with the setting on is the right
one: up to 13 pixels as the camera goes down into a place of the map, 270 in 1 picture of 160 of the board
turned by the Hand camera. A guess by
the screen word that is wrong with the setting off (a card's art beside the Library's
monster, in 1 frame of some 400) is as wrong with it on.

**In a state** a marker of a frame already drawn is made nothing (`blank_markers`), as its
words may be left in a buffer. It is one only if all five of its words are there
(`in_buffers`): a newer packet can begin on the last of them, and blanking its tag cuts
the list, which ends the game that loads the state. A frame ends as the game begins the
next (`GpuModel_FrameOver`), drawn or not.

**A mesh goes** once its model has, its last pose was listed and drawn, and the software
GPU holds none of it (`GpuModel_Replayed`); its vertices in the GPU's memory with it.

## A texture pack's image

A pack's image on a texel that the mesh reads (`GpuModel_Painted`) changes the program, not the way. The picture asks for the image
of each polygon as it does for a polygon that comes by itself, by its first corner's texel, depth and palette
(`GpuModel_FirstTexel`, `TexturePack_EntryFor`), and draws the stretch with `model_packed`: the picture's own shader with its pack
branch, so the pixels are the same.

- **One draw.** Where the polygons are parted into a run each time the image changes, up to one for each polygon, a mesh's images are put side
  by side in one texture, its sheet (`PackedMesh`), the tallest first and no larger than they need. Each corner says which image it
  has, 0 none, and a texture of numbers where that lies and what of the texture it covers. The list grows as images are read or a palette calls for another. For
  the first stretch of a pose in a replay those of the whole mesh are asked for, what does not face us too, so that its next stretch and its next pose change nothing: a change of what this flush has drawn
  already flushes first, which ends a list in its middle, and with anti-aliasing in a phone's tiles the edges drawn until then are taken for whole pixels. The log
  counts such flushes, and the draws that had other images than they were gathered with (`stale`), which is never to be any;
  `MEMORIES_GPU_MODELS_CHECK=again` has every image asked for anew while a draw waits that has it.
- **All sheets together** take 64 MB on OpenGL ES, whose graphics memory is a phone's only one, and 256 on a desktop (`SHEETS_MOST`; `MEMORIES_GPU_MODELS_SHEETS_KB`). For a new one those of models
  that were not drawn in the last replay go, the longest unused first. They go with the pack, too. Images that do not fit are drawn from their own
  textures, a run for each change (`MEMORIES_GPU_MODELS_CHECK=apart`: always).
- **How many:** a mesh may have 2,047 images (`PACKS_MOST`; `MEMORIES_GPU_MODELS_PACKS` allows fewer). The port traces an image for each piece and palette, so the disc's monsters have up to some
  300. They are counted before a mesh is first posed under a map (`packs_fit`), and past it the drivers make its polygons, with their exact places. Should a mesh come to have more later, one
  frame has its polygons by whole pixels, and the drivers have it from then on (`GpuModel_PackRefused`).
- **The software raster** takes the pack's colours at 1x from the shadow of VRAM, for the reading that comes first of several: which polygons
  do is asked as the marker comes and kept behind its words, a bit each, and what the mesh reads of the shadow is frozen with the held work (`model_shadows`, `hold_as`).
- The program is made with the first picture if there is a pack, or as the first replay ends after one was switched on; it is
  tried with a pixel of an image in a sheet. Without it such models are the drivers' polygons (`GpuModel_SetPacked`).
- Polygons still, under a pack: a tint that subtracts, as an image may be there where the console has no texel, and more images on one mesh than it may have.

`tools/pc/test_pack_models.py` (with a disc) makes a pack of patterns over two battles, the board and the campaign map and plays them off and on, also with few images and little
memory allowed.

## Still polygons

Decided before the drivers run, so a frame has one way or the other whole:

- Internal 1x (Video > Original console look too), the software picture, the x11 backend, a picture of a mod's own
  recorder, a program that does not link;
- the first drawing after a load;
- while a card burns away with what stands on it (`SoftGpu_SetFadeRegions`) and
  while textures are dumped: both go polygon by polygon;
- a tint that subtracts on a model with 16-bit textures, or a polygon that
  subtracts by itself (no model of the disc has either);
- a tint that blends on a model whose other polygons have a blend mode in their
  pages that, ORed with the tint's, subtracts where the tint adds, or the
  other way;
- more than 512 poses made before the picture has drawn the first of them;
- the console's fifth blend, each polygon twice: the service does not offer it,
  an attack's module may ask for it;
- a model whose records an attack's module has written over, while the attack
  goes on (the attacker's and the target's are looked at for as long as they are
  loaded; after it, what was left there is taken anew);
- a model sorted in the scratch area because there is no packet area.

A model that turns out not to be what its mesh was taken from in the middle of a
drawing has what was left out written after all, exact places and edges too, and the drivers go on
(`undone` in the log); at the third time it stays with them.

## Looking at it

`MEMORIES_TRACE=frames` counts poses, markers and what was made polygons after
all. `MEMORIES_GPU_MODELS_CHECK=packets` has the drivers sort their polygons as
ever and compares each with what the pose gives (any scale, no picture needed).
`MEMORIES_GPU_MODELS_CHECK=shader` reads back what the vertex shader made of
every polygon drawn and compares it with the CPU's.
`MEMORIES_GPU_MODELS_CHECK=depths` has the GTE project a mod's models too, so that what is
looked up by its screen word with Precise geometry finds what it does with the setting off.
`MEMORIES_GPU_MODELS_CHECK=parted` gives a list up at more than 3 pieces.
`MEMORIES_GPU_MODELS_CHECK=refuse` has the driver fail its trial,
`MEMORIES_GPU_MODELS_CHECK=memory` has the first trial find no memory.

On a Galaxy A22 (Mali-G52), ten monsters on the field at 4x: game and present
27.4 ms a frame with the setting off (about 36 frames a second), 13.8 with it on
(60). The Library's one monster is no faster for it: 27.6 ms a frame off, 27.7 on.
Forty pairs of pictures there, each pair from one state, were the same at 2x; at 4x
one pixel of 46 million differed, by 10 levels.

Tests: `tests/pc/gpu_model_test.c` (records of every kind through the real
drivers, against the packets, the list and VRAM), `tests/pc/gpu_fog_test.c` (the same for
the fog drivers), `tests/pc/model_service_test.c`
(the service sees no difference), `tools/pc/test_gpu_models.py` (the game with a
disc, on and off, and with the picture's program alone; `--set pgxp=1` with depths;
scenes `library` and `library-kept` for the game's own, and `library-states`, which saves
a state in every frame and walks its lists; `monsters-37`, `-272` and `-777`, Exodia, for
battles; `ground-map`, `-coup` and `-arena-0` to `-6` for the ground, `-shrine` and `-hand` for frames that the drivers have after all; `boot-window --gles` for what the trial leaves bound to SDL's renderer). In a 3D battle
`MEMORIES_GPU_MODELS_CHECK=packets` compares both monsters too, with no marker made.

That a marker in the ordering table is what the replay draws in its place comes
from pull request #636 (Syzzle07).
