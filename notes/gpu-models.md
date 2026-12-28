# Models drawn by the GPU

Video > 3D models on the GPU (`gpu_models`, `MEMORIES_GPU_MODELS`): on by
default, off on macOS until it has been tried there. With it, the models the
model service draws for mods (`notes/model-service.md`: 3D Monsters', a
script's) are drawn by the GPU at Internal 2x and up. Off, they are what the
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
  themselves (`GpuModel_InPackets`), and put back as it was after: no state has a marker. Most attacks'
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
  once a context, as soon as a mod is there that may draw models, a sample is drawn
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
drawing has what was left out written after all, and the drivers go on
(`undone` in the log); at the third time it stays with them.

## Looking at it

`MEMORIES_TRACE=frames` counts poses, markers and what was made polygons after
all. `MEMORIES_GPU_MODELS_CHECK=packets` has the drivers sort their polygons as
ever and compares each with what the pose gives (any scale, no picture needed).
`MEMORIES_GPU_MODELS_CHECK=shader` reads back what the vertex shader made of
every polygon drawn and compares it with the CPU's.
`MEMORIES_GPU_MODELS_CHECK=refuse` has the driver fail its trial,
`MEMORIES_GPU_MODELS_CHECK=memory` has the first trial find no memory.

On a Galaxy A22 (Mali-G52), ten monsters on the field at 4x: game and present
27.4 ms a frame with the setting off (about 36 frames a second), 13.8 with it on
(60).

Tests: `tests/pc/gpu_model_test.c` (records of every kind through the real
drivers, against the packets, the list and VRAM), `tests/pc/model_service_test.c`
(the service sees no difference), `tools/pc/test_gpu_models.py` (the game with a
disc, on and off, and with the picture's program alone; `--set pgxp=1` with depths).

That a marker in the ordering table is what the replay draws in its place comes
from pull request #636 (Syzzle07).
