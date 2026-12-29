# The model service

`src/pc/models/model_service.h` draws the battle's 3D models, and flat
pictures among them, for mods. A script's `yfm.model` sits on it, and with that
`mods/3d-monsters`, which was the C mod it came from. The header is the reference
for each call. This note is what it does not say.

- **What moved.** The cache's arenas and texture banks, loading a record,
  sorting a model into the game's table, measuring it, and the attack's
  effects came from that mod's C as they were, in the same order of calls:
  the pictures are the same words of VRAM, but for a mod turned
  off and on again in a duel: it lets its models go then, and they start from
  the beginning of their rest. What stayed in the mod is where a
  monster stands, how big it is fitted, which one is let go for another, the
  fight's story and its sounds.
- **Entries.** 24 models (12 an owner) and 48 pictures (24 an owner). Entry
  `i` has the arena at `0x90000000 + i * 0x40000`, mapped on its first use for
  the life of the process, and texture bank 1 to 12 or 19 to 30
  (`soft_gpu.h` lists who has the rest). Two pictures share a bank with a
  model: they take its rows above 0xF0, the model those below.
- **The star.** A record has two attacks, rows 3 and 4, each with textures and
  a control module of its own. The game picks by the Guardian Star that the
  card was put down with (`guardian_star_selection`, flag 0x200 of the card's
  record; in a battle, of `gDuel_awSavedRecordFlags`), and so does
  `ModelService_Load`'s last argument. It was called the stance and read as
  attack or defence position, which has no say in it: `ModelSaved.stance` and
  the log's "stance" keep that name, and the numbers mean what they did. 3D Monsters
  passes the star (`tests/pc/lua_monster_stars_test.py` compares its fights
  with the 3D battle's); up to its version 1.0, in C, it passed the position.
- **A pass** borrows the game's model slot 0 and sets the camera once;
  `ModelService_Begin` and `_End` are only that. A model moves on once a pass.
  With `restore` 0 the geometry registers keep the field's camera, which is
  how 3D Monsters always left them on the field seen across. A pass its
  owner did not end is ended when the mod's callback returns, a frame's or an
  event's (that one, not one called inside it: `Mods_CallEnds`), and before the frame's first one (`Mods_ModelsReturned`, set by the
  service).
- **Room for polygons.** A record's polygons are counted as it is parsed
  (`BattleModels_LastCount`), so nothing is sorted or measured where they
  might not all fit: not in the game's frame buffer, not in the scratch area.
  What does not fit goes to the mods' packet area (`pc/memory.h`), and with no
  room there either it is sorted in the scratch area, then its effects, and
  each moved to the game's buffer if it turned out to fit. Known limit: a
  model of more than 74,432 bytes of polygons (none of the disc's) is then
  left out, and cannot be measured. A pose with
  `leave_out` is not drawn at all in a frame whose own buffer is nearly full;
  3D Monsters sets it, because its frames always went so.
- **Who draws the polygons.** At Internal 2x and up the GPU does
  (`notes/gpu-models.md`): the drivers leave them out, a marker goes into the
  scratch table for them, and all that the service counts and measures is what it
  was.
- **A mod's own scenes** (`notes/gpu-scenes.md`) are kept elsewhere
  (`src/pc/render/gpu_scene.c`), under handles of the same numbering. There is
  nothing of the game in one, so a loaded state leaves them with their owners.
- **A drawing poses the parts.** `Model_SeekSlotAnimation` and
  `Model_UpdateSlotAnimation` only set the parts' sequences; `Model_DrawSlot`
  interpolates them as it draws (libhmd's interpolation is a primitive) and
  leaves them a step along. So `ModelService_Body` tells where the body was
  last drawn, and a second drawing before the model has moved on shows it a
  step later, for most models in most rows. 3D Monsters has always sized its
  monsters that way (`fit` measures up to five times), so the service keeps
  it; `ModelService_Settle` puts the parts back for who wants the same
  answer twice.
- **Tint and blend** are the slot's own (`Model_DrawSlot`). The hardware
  blends only texels whose color has bit 15, so a model that blends samples
  copies of its palettes with that bit, kept in the same bank. 3D Monsters
  uses neither.
- **Save states.** The service keeps nothing in a state by itself, and lets
  every owner's handles go when one is loaded, before any mod's reset
  (`Mods_ModelsForget`). An owner saves `ModelSaved` for each of its handles in
  its own registered state and restores them, under the same numbers if it
  asks.
  With its `shown_row` the model is first posed where it was last drawn, so
  that what is worked out from its body is right in the first frame. A model
  drawn twice in a pass has moved on after the first, and the second left its
  parts a step along from there, which the next frame's drawing starts from:
  `shown_row` is then less than 0, how often it was, and the load draws it as
  often again (32 times at most).
- **An attack's effects** run a control module where a 3D battle has its own
  (0x8013A000). If anything but the service and that module writes there, the
  effects end and the memory is left as it is. The module is read from the
  record as the effects start: right behind the model data, where the duel
  keeps it, the setup of card 396 writes over it. Effects cut short give the
  field the light back that their module changed; a state made meanwhile
  keeps what it was (`ModelService_State`), as the effects are in none.
  While a 3D battle of the game's own is on or being read (slots 0 and 1)
  none are started: its modules are in that memory.
- **What a load borrows of VRAM** (0,240 256x272 and 512,242 256x1) is read
  back and uploaded again, with the words' places on the disc
  (`TextureDump_TagsKeep`, `_TagsReturn`). In a fight the attack card's art is
  there: without them a texture pack's art on that card gave way to the
  disc's until the next upload of it.
- **Time.** `ModelService_Load` takes about a VBlank of the game's clock, as
  the loader polls it; `ModelService_Restore` holds the clock and takes none.
- **Names lent to mods.** The functions are in the export table because
  3D Monsters was built as a C mod, and a copy of that one in a player's mods
  folder still calls them. They are not part of the mod API
  (`modapi.h`), but a release that ships them fixes their names and types for
  later ones (`tools/pc/check_mod_abi.py`).
- **Tests.** `tests/pc/model_handles_test.c` (who holds what) runs anywhere;
  `tests/pc/model_service_test.c` runs the whole unit over stand-ins of the
  game's functions, as a 32-bit Linux program, and
  `tests/pc/lua_3d_monsters_test.lua` 3D Monsters over a stand-in of
  `yfm.model`.
