"""Shared PC target metadata, game inventory, and native source selection."""

import os
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import model_gate  # noqa: E402

# Declared deployment baseline; runtime compatibility is validated separately.
MACOS_MINIMUM = "11.0"

# Keep host platform, machine architecture, native calling ABI, and guest
# memory strategy explicit.  In particular, Windows x64 and Linux x64 are
# still the fixed address G32 build; only macOS ARM64 uses translated guest
# memory.
TARGETS = {
    "linux": {
        "platform": "linux",
        "architecture": "i386",
        "abi": "sysv-ilp32",
        "memory_model": "fixed-32",
        "guest_assembly": "i386",
        "driver": "build_game32.py",
        "build": "tmp/pc/game32",
        "executable": "memories-pc",
    },
    "windows": {
        "platform": "windows",
        "architecture": "i686",
        "abi": "windows-ilp32",
        "memory_model": "fixed-32",
        "guest_assembly": "i386",
        "driver": "build_game32.py",
        "build": "tmp/pc/win32",
        "executable": "memories-pc.exe",
    },
    "windows-x64": {
        "platform": "windows",
        "architecture": "x86_64",
        "abi": "windows-llp64",
        "memory_model": "fixed-32",
        "guest_assembly": "x86_64",
        "driver": "build_game32.py",
        "build": "tmp/pc/win64",
        "executable": "memories-pc.exe",
    },
    # The 64-bit Linux game (notes/pc-build.md, "64-bit Linux"), not packaged
    # yet. LP64 on x86-64 with the fixed guest addresses and
    # G32 pointers, as windows-x64 is on LLP64: its assembly is the x86-64
    # one, written for both ABIs.
    "linux-x64": {
        "platform": "linux",
        "architecture": "x86_64",
        "abi": "sysv-lp64",
        "memory_model": "fixed-32",
        "guest_assembly": "x86_64",
        "driver": "build_game32.py",
        "build": "tmp/pc/linux64",
        "executable": "memories-pc",
    },
    "android-arm64-v8a": {
        "platform": "android",
        "architecture": "arm64",
        "abi": "android-lp64",
        "memory_model": "fixed-32",
        "guest_assembly": "aarch64",
        "driver": "build_game32.py",
        "build": "tmp/pc/android-arm64-v8a",
        "executable": "libgame.so",
    },
    "android-x86": {
        "platform": "android",
        "architecture": "i386",
        "abi": "android-ilp32",
        "memory_model": "fixed-32",
        "guest_assembly": "i386",
        "driver": "build_game32.py",
        "build": "tmp/pc/android-x86",
        "executable": "libgame.so",
    },
    # Android arm64 on the translated backend (build_arm64.py --target
    # android-arm64-translated): no fixed host address anywhere
    # (notes/pc-build.md, "Android arm64").
    "android-arm64-translated": {
        "platform": "android",
        "architecture": "arm64",
        "abi": "android-lp64",
        "memory_model": "translated-32",
        "guest_assembly": "translated-arm64",
        "driver": "build_arm64.py",
        "build": "tmp/pc/android-arm64-translated",
        "executable": "libgame.so",
    },
    "macos": {
        "platform": "macos",
        "architecture": "arm64",
        "abi": "darwin-lp64",
        "memory_model": "translated-32",
        "guest_assembly": "translated-arm64",
        "driver": "build_arm64.py",
        "build": "tmp/pc/macos",
        "executable": "memories-arm64",
    },
}

# Lua 5.4 and the port's side of it, for script mods (src/pc/mods/lua_runtime.h). Every game has them, as native
# code.
LUA_SOURCES = {
    path.relative_to(ROOT).as_posix()
    for path in (*(ROOT / "src/pc/third_party/lua").glob("*.c"), *(ROOT / "src/pc/mods").glob("lua_*.c"))
}

# Its names, and those of the in-game editor that runs on it (how it writes a mod, the disc's cards), are not lent to code mods (nor their headers,
# build_game32.py write_sdk): once lent, they could never change. Nor are those of the models the GPU draws
# (render/gpu_model.h, gpu_scene.h, models/skins.h), which a mod gets through the model service.
LUA_NAME = re.compile(r"GpuModel_|GpuScene_|Glb_|Skins_|BattleModels_Skin|Model_GpuUnit|lua(open|i|[A-Z])?_|MemoriesLua|Editor(Window|Ui|Data)_|JsonText_|ModProject_|Cards_(Disc|OnScreen)")


BACKENDS = {
    "sdl": [
        "src/pc/platform/sdl.c",
        "src/pc/render/gl_picture.c",
        "src/pc/render/present_pass.c",
        "src/pc/render/overlay_gl.c",
    ],
    "x11": [
        "src/pc/platform/x11.c",
        "src/pc/platform/audio_alsa.c",
        "src/pc/platform/gamepad_evdev.c",
    ],
}

MODULES = [
    ("main_menu", "src/overlays/main_menu/*.c", 0x0F, 0),
    ("password", "src/overlays/password/*.c", 0x15, 0x80168000),
    ("overworld", "src/overlays/overworld/*.c", 0x14, 0x80168000),
    ("free_duel", "src/overlays/free_duel/*.c", 0x13, 0x80168000),
    ("duel_effects", "src/overlays/duel_effects/*.c", 0x18, 0x80146000),
    ("credits", "src/overlays/credits/*.c", 0x10, 0x80180000),
]
# MODEL.MRG's control modules: one module per slot for each shape the tables
# say is native (config/pc/model_gate.csv, the variant modules;
# config/pc/model_primary_gate.csv, the primary ones), linked at the slot base.
# Their addresses come from the C (tools/pc/model_gate.py), not from a retail
# ELF, and they are gated like the effect bank: src/pc/overlays/model_modules.c
# runs the C for the retail code and interprets any other.
MODEL_MODULES = [
    (row.module(slot), model_gate.source_patterns(row, slot), row.identifier(slot), row.KIND.base[slot])
    for row in model_gate.native_rows() + model_gate.native_primary_rows() for slot in "AB"
]
MODULES += MODEL_MODULES
# Port functions a code mod may not bind to (src/pc/mods/exports.h): a mod
# that reads VRAM raw would see what a kept-back raster has not drawn yet,
# and the settle observer is the tests'. soft_gpu.h declares them only
# outside MEMORIES_MOD. Left out of the exports, they are never pinned
# (tools/pc/check_mod_abi.py). Mods_VramUsersChanged: the 32-bit table
# leaves every Mods_ name out, the arm64 one only these; a mod that set it
# would keep the software GPU from hearing of its VRAM binding.
# SoftGpu_CopyTaken, SoftGpu_CopyApart, SoftGpu_CopyPatches and SoftGpu_SetCopyReach: the OpenGL
# picture's copy of VRAM; a mod that called them would lose the deferred
# raster's patches.
# Settings_Override and Settings_DropOverrides: a replay's hold on the settings
# (settings.h); a mod that set one would change what the viewer's game does,
# and a replay that ended would give it back. The named ones and the Stored
# readers and writers (a replay's mod set and options, settings.h), Mods_Replay*
# (the registry of mods.h), Mods_LookOnly, Mods_DataHash and Paths_SetModDataDir
# (paths.h): a replay's mods are the port's to hold, never a mod's.
# ReplayFile_*ModData* and Mods_ReplayData*: a replay's copy of a code mod's own
# folder (replay_file.h, mods.h): which mod's, and what a play puts there, is the
# recorder's to say, never a mod's.
# Pgxp_Positions and after: how the game's own polygons get their exact places
# (pgxp.h); a mod has Pgxp_Stored and Pgxp_AddPrim, as ever.
# OverlayGl_SinkIn and after: the window's side of the mods' overlays (render/overlay_gl.h).
NOT_LENT_TO_MODS = {"Pgxp_Positions", "Pgxp_StoredTo", "Pgxp_StoredAt", "Pgxp_Copied", "Pgxp_StateLoaded", "Pgxp_Edge", "Pgxp_Edges",
                    "Pgxp_EdgeAt", "Pgxp_DropEdges", "Pgxp_MoveEdges", "Pgxp_EdgesFlat", "Pgxp_EdgesLast", "Pgxp_EdgesBegin",
                    "Pgxp_EdgesNode", "Pgxp_EdgeBefore", "Pgxp_EdgesOnto", "Pgxp_EdgesEnd", "Model_FogLeftOut", "Model_FogBlock", "Memories_SetAsideModPackets", "Memories_ModPacketsAside",
                    "BattleModels_RoomFrom", "Memories_GteHold", "Memories_GpuNode", "Memories_GpuWhole", "WholeQuad_Active",
                    "WholeQuad_Add", "WholeQuad_Begin", "WholeQuad_Node", "WholeQuad_At", "WholeQuad_NextFrame", "WholeQuad_Stats", "SoftGpu_SetEdges",
                    "SoftGpu_VramRaw", "SoftGpu_SettleObserver", "SoftGpu_SetDeferred", "SoftGpu_Deferred",
                    "SoftGpu_SetModVramUsers", "SoftGpu_HoldClock", "SoftGpu_InTick", "SoftGpu_Clock",
                    "SoftGpu_DeferredStats", "SoftGpu_UndoSaves", "SoftGpu_CopyTaken", "SoftGpu_CopyApart", "SoftGpu_CopyPatches", "SoftGpu_SetCopyReach",
                    "SoftGpu_BankWritten", "SoftGpu_BankStamp", "SoftGpu_CopyKept", "SoftGpu_HoldsModels",
                    "SoftGpu_FadeRegions",
                    "OverlayGl_SinkIn", "OverlayGl_Refused", "OverlayGl_Any", "OverlayGl_Stop", "OverlayGl_ReadStats",
                    "Mods_VramUsersChanged", "Mods_OnForRefresh", "Mods_ModelsForget", "Mods_ModelData", "ModelCheck_Rest", "Mods_ModelsReturned", "Mods_ModelsFrame",
                    "Mods_CallBegins", "Mods_CallEnds", "Mods_CallsForgotten", "Mods_CallsUnderWay", "ModelService_State",
                    "Settings_Override", "Settings_DropOverrides",
                    "Settings_OverrideNamed", "Settings_OverrideNamedPrefix", "Settings_NamedOverridden",
                    "Settings_GetStoredNamed", "Settings_SetStoredNamed", "Settings_RemoveStoredNamed",
                    "Settings_VisitStoredNamed", "Mods_ReplayBegin", "Mods_ReplayAdd", "Mods_ReplaySetting",
                    "Mods_ReplayHeld", "Mods_ReplayChanged", "Mods_ReplayDifferences", "Mods_ReplayHash",
                    "Mods_ReplaySetLine", "Mods_ReplaySettingsLine", "Mods_LookOnly", "Mods_DataHash",
                    "Paths_SetModDataDir", "Paths_ModDataDir", "Settings_Hold", "Settings_SetNow", "Settings_LookHolds",
                    "Settings_FirstStart", "Settings_NewInstall", "Settings_SetNewInstall",
                    "Menu_FirstPicture", "Menu_PictureTried", "Menu_PictureShown", "Menu_PauseTrial", "Settings_StartAt",
                    "Settings_Stored", "Menu_PictureWatched", "Menu_PictureFrame", "Platform_PlainPace", "Platform_TestPicture",
                    "PictureGuard_Refuses", "PictureGuard_Begin", "PictureGuard_Leave", "PictureGuard_Frame", "GlPicture_SamplesWay",
                    "Mods_HasPictures", "Mods_ReplayPictures", "Mods_ReplayPicturesDiffer", "Mods_ReplayPicturesLine",
                    "Recorder_DeckSlots", "Recorder_ReplayState", "Recorder_Frame", "Settings_GetPending",
                    "ReplayFile_SnapshotModData", "ReplayFile_DropModDataSnapshots", "ReplayFile_AddModData",
                    "ReplayFile_ModDataLine", "ReplayFile_ModDataWord", "ReplayFile_ModDataStatus",
                    "ReplayFile_UnpackModData", "Mods_ReplayDataOptOut", "Mods_ReplayDataReadCount", "Mods_ReplayDataReadAt",
                    "Mods_ReplayDataReadOverflow", "Mods_ReplayDataNoteOpen", "Mods_ReplayDataHook",
                    "Memories_StateSaveToMemory", "Memories_StateLoadFromMemory", "Memories_StateImageFree",
                    "Memories_StateLastTimes", "Memories_NativeStateSaveToMemory",
                    "Memories_NativeStateLoadFromMemory", "Memories_StateAtBoundary", "Memories_NativeStateAtBoundary",
                    "StatePages_Create", "StatePages_Destroy",
                    "StatePages_Add", "StatePages_Release", "StatePages_Assemble", "StateImage_Size",
                    "StateImage_Pages", "StatePages_UniqueBytes", "StatePages_OverheadBytes",
                    "StatePages_Images", "StatePages_Dropped", "StatePages_SetAllocator", "StatePages_AssembleInto",
                    "Memories_StateNoteGap", "Memories_NativeStateLastTimes",
                    "Memories_StateMemoryOpen", "Memories_StateMemoryFailed", "Memories_StateGapRestart",
                    # A replay's checkpoints (replay_seek.h): the recorder's alone, LibDs_MovieStreaming, which
                    # it asks libds.c whether a movie streams (state.h), and DeckMenu_Pending (deck_menu.h).
                    "ReplaySeek_Configure", "ReplaySeek_Every", "ReplaySeek_Budget", "ReplaySeek_Due", "ReplaySeek_Add",
                    "ReplaySeek_Count", "ReplaySeek_UniqueBytes", "ReplaySeek_Newest", "ReplaySeek_At",
                    "ReplaySeek_Counts", "ReplaySeek_Report", "ReplaySeek_Free", "ReplaySeek_ThinPass", "ReplaySeek_Thin",
                    "ReplaySeek_LeftOut", "LibDs_MovieStreaming", "DeckMenu_Pending",
                    "Mods_WorksUnderWay", "Mods_StateLoaded", "Recorder_JumpLoads", "ReplaySeek_Held",
                    # The play's files as a checkpoint had them (replay_folders.h), the card's acknowledgment a seek puts
                    # back (libmcrd.c), the restart of a seek before the first checkpoint (replay_file.h, platform.h).
                    "ReplayFolders_Each", "ReplayFolders_Take", "ReplayFolders_Keep", "ReplayFolders_Release",
                    "ReplayFolders_Restore", "ReplayFolders_Files", "ReplayFolders_Size", "ReplayFolders_Bytes",
                    "LibMcrd_Announced", "LibMcrd_ProgressChanged", "ReplayFile_SetNextSeek",
                    "Platform_RestartKeepsControl", "Recorder_SeekRestart", "Recorder_SeekRestartFrame",
                    "ControlNet_StopListening",
                    # The replay remote and its strip (replay_remote.h): the viewer's pad, File > Replay and the play's
                    # clock are the port's, never a mod's.
                    "ReplayRemote_Kind", "ReplayRemote_KindName", "ReplayRemote_ButtonName", "ReplayRemote_ParseAt",
                    "ReplayRemote_Edges", "ReplayRemote_Goal", "ReplayRemote_FrameAt", "ReplayRemote_VBlankAt",
                    "ReplayRemote_Clock", "ReplayRemote_Poll", "ReplayRemote_Frame", "ReplayRemote_Point",
                    "ReplayRemote_Press", "ReplayRemote_On", "ReplayRemote_Strip", "ReplayRemote_StripSignature",
                    "ReplayRemote_PadTaken", "ReplayRemote_Bits", "ReplayRemote_GameMask",
                    "Recorder_SeekByRemote", "Recorder_SeekRetarget", "Recorder_SeekToggleLandPause", "Recorder_Play",
                    "Recorder_PlayClock", "Recorder_Notify", "Control_RestartPlay", "ReplaySeek_ClockAdd",
                    "ReplaySeek_Clock", "ReplaySeek_ClockFree", "Platform_DevicePad",
                    # ...and its strip's layout and art (replay_strip.h, box_art.h).
                    "ReplayStrip_Layout", "ReplayStrip_Hash", "BoxArt_Ready", "BoxArt_Part", "BoxArt_Ramp", "BoxArt_Reset",
                    # A card's text longer than its view (card_text.h): how its box is made again may still change.
                    "CardPassword_AfterViewer", "CardPassword_AfterLibrary",
                    "CardText_Page", "CardText_Update", "CardText_Scroll", "CardText_Remake",
                    "TextDrag_Area", "TextDrag_Press", "TextDrag_On", "TextDrag_Move", "TextDrag_Lift", "TextDrag_Bits"}
MODULE_CONFIG = {"overworld": "overworld_before_coup"}
GATED_MODULES = {"duel_effects", "credits"} | {name for name, _, _, _ in MODEL_MODULES}
# The modules that have no retail ELF or function list in config/slus_01411.
SOURCE_ADDRESSED_MODULES = {name for name, _, _, _ in MODEL_MODULES}

COMMON_FILES = [
    "rng.c",
    "compat/fs.c",
    "compat/gte.c",
    "compat/pgxp.c",
    "compat/pgxp_edges.c",
    "compat/libgs_ot.c",
    "render/packets.c",
    "render/gl_mesh.c",
    "render/png_cache.c",
    "mod_packets.c",
    "render/soft_gpu.c",
    "render/gpu_model.c",
    "render/gpu_scene.c",
    "render/whole_quad.c",
    "models/skins.c",
    "models/glb.c",
    "render/texture_dump.c",
    "render/texture_pack.c",
]
FIXED_MEMORY = {
    "src/pc/guest/resolve.c",
    "src/pc/guest/image.c",
    "src/pc/guest/branch_thunks.c",
    "src/pc/guest/state.c",
}


# The model polygon drivers upstream writes as C for the MIPS build only: GCC
# output that tools/project/asm_massage.py rewrites into the hand-written
# originals (the .massage folders beside them), over the GTE's registers. The
# port's native forms are src/pc/overrides/model_polygon_drivers.c, under the
# same names, so these units are not compiled for a host.
MIPS_ONLY_UNITS = {
    "src/game/polygon_renderers.c",
    "src/game/shared_polygon_renderers.c",
    "src/game/wireframe_renderers.c",
}
# Units only another region's executable or modules link (the US build's
# config/slus_01411 names none of them): the Japanese build's extra glyph
# records, the PAL credits' presentation and the PAL duel_effects' copy of
# DuelEffect_InitHalfStepXZRingVertices (polygon_vertices.c holds the US one).
REGIONAL_UNITS = {
    "src/game/text_glyph_records.c",
    "src/overlays/credits/pal_presentation.c",
    "src/overlays/duel_effects/height_ring.c",
}
NOT_HOST_UNITS = MIPS_ONLY_UNITS | REGIONAL_UNITS


# A pointer of the wrong type in the port's own C (src/pc, not the decompiled
# game, which is full of them by nature) is an error: `unsigned *` for
# `size_t *` is the same type on 32 bits and writes past the variable on 64.
# llvm-mingw's clang rejects these by default; the pinned clang 21 and the
# NDK's only warn, and say nothing under -w.
POINTER_ERRORS = ["-Werror=incompatible-pointer-types", "-Werror=int-conversion"]
_POINTER_SILENCERS = {"-w", "-Wno-incompatible-pointer-types", "-Wno-int-conversion"}
# -w silences a -Werror= too (only clang's errors by default survive it), and
# -Wno-everything would drop those errors: a unit built with -w loses it and
# names its loud warnings instead.
_QUIET = ["-Wno-pointer-to-int-cast", "-Wno-gnu-folding-constant", "-Wno-incompatible-library-redeclaration",
          "-Wno-unknown-warning-option"]


def pointer_checked(source, flags):
    """A unit's compile flags, with POINTER_ERRORS if it is the port's own."""
    if not source.startswith("src/pc/"):
        return flags
    quiet = _QUIET if "-w" in flags else []
    return [flag for flag in flags if flag not in _POINTER_SILENCERS] + quiet + POINTER_ERRORS


def game_sources():
    """Return the shared resident and overlay inventory for every target."""
    groups = {
        "resident": sorted(
            unit
            for directory in ("src/game", "src/pc/game")
            for unit in (path.relative_to(ROOT).as_posix() for path in (ROOT / directory).glob("*.c"))
            if unit not in NOT_HOST_UNITS
        )
    }
    groups.update(
        (
            name,
            sorted(
                unit
                for one in ((pattern,) if isinstance(pattern, str) else pattern)
                for unit in (path.relative_to(ROOT).as_posix() for path in ROOT.glob(one))
                if unit not in NOT_HOST_UNITS
            ),
        )
        for name, pattern, _, _ in MODULES
    )
    return groups


def native_sources(target, backend="sdl"):
    """Select native C and assembly from a complete target descriptor."""
    if not isinstance(target, dict):
        raise ValueError("A complete PC target descriptor is required")
    architecture = target.get("guest_assembly")
    memory_model = target.get("memory_model")
    if architecture not in {"i386", "x86_64", "aarch64", "translated-arm64"}:
        raise ValueError("Unsupported guest assembly target: " + str(architecture))
    if memory_model not in {"fixed-32", "translated-32"}:
        raise ValueError("Unsupported guest memory model: " + str(memory_model))
    if (architecture == "translated-arm64") != (memory_model == "translated-32"):
        raise ValueError(
            "Translated ARM64 assembly and memory model must be selected together"
        )
    if backend is not None and backend not in BACKENDS:
        raise ValueError("Unsupported PC backend: " + str(backend))

    patterns = [
        "guest/*.c",
        "sdk/*.c",
        "platform/*.c",
        "overlays/*.c",
        "overrides/*.c",
        "audio/*.c",
        "mods/*.c",
        "models/*.c",
        "debug/*.c",
        "cards/*.c",
        "duel_view/*.c",
        "free_duel/*.c",
        "saves/*.c",
        "text/*.c",
        "tower/*.c",
    ]
    sources = {
        path.relative_to(ROOT).as_posix()
        for pattern in patterns
        for path in (ROOT / "src/pc").glob(pattern)
    }
    sources.update("src/pc/" + path for path in COMMON_FILES)
    backend_sources = {source for files in BACKENDS.values() for source in files}
    sources.discard("src/pc/platform/android_loader.c")
    sources.difference_update(backend_sources)
    if backend:
        sources.update(BACKENDS[backend])

    assembly = sorted(
        path.relative_to(ROOT).as_posix()
        for path in (ROOT / "src/pc/guest").glob("*.S")
        if path.name.endswith(
            {
                "i386": "_i386.S",
                "x86_64": "_x86_64.S",
                "aarch64": "_aarch64.S",
                "translated-arm64": "_arm64.S",
            }[architecture]
        )
    )
    sources.difference_update(FIXED_MEMORY)
    if memory_model == "fixed-32":
        # The fixed-address engine and branch thunks are part of the memory
        # contract shared by i386, i686, Windows x64, and Android ARM64.
        sources.update(FIXED_MEMORY)
        sources.update(assembly)
        sources = {
            source
            for source in sources
            if not source.startswith("src/pc/guest/translated")
            and source != "src/pc/guest/state_translated.c"
        }
        sources.discard("src/pc/memory.c")
        sources.discard("src/pc/guest/state_translated.c")
    else:
        sources.add("src/pc/memory.c")
        sources.add("src/pc/guest/state_translated.c")
        sources.update(
            path.relative_to(ROOT).as_posix()
            for path in (ROOT / "src/pc/guest").glob("translated*.S")
        )
    sources.update(LUA_SOURCES)
    return sorted(sources)


_QUOTED_INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.M)
_SRC = os.path.join(str(ROOT), "src")
_INCLUDES: dict = {}
_MTIMES: dict = {}


def _includes(path: str) -> tuple:
    """The files a file names in quoted #includes, found as the compiler
    finds them: beside the file, then in src/ (-Isrc). Read once per build;
    an #include under an #if counts too, which can only rebuild more."""
    found = _INCLUDES.get(path)
    if found is None:
        try:
            with open(path, encoding="utf-8", errors="replace") as handle:
                text = handle.read()
        except OSError:
            text = ""
        found = []
        folder = os.path.dirname(path)
        for name in _QUOTED_INCLUDE.findall(text):
            for candidate in (os.path.join(folder, name), os.path.join(_SRC, name)):
                candidate = os.path.normcase(os.path.normpath(candidate))
                if _mtime(candidate) is not None:
                    found.append(candidate)
                    break
        found = _INCLUDES[path] = tuple(found)
    return found


def _mtime(path: str):
    if path not in _MTIMES:
        try:
            _MTIMES[path] = os.stat(path).st_mtime
        except OSError:
            _MTIMES[path] = None
    return _MTIMES[path]


def newest_input(source: str) -> float:
    """The newest modification time of a unit and of every file it pulls
    in by quoted #include, transitively. A slot B wrapper includes its slot A
    C file (src/native_overlays/*_slot1): build_game32.py's object-is-newer
    check compares the object with this, not with the unit and the headers
    alone, or an edit of slot A's C leaves slot B's object stale.
    (build_arm64.py starts over whenever any source's content changes.) Times are
    read once per build, which runs after the sources are written."""
    start = os.path.normcase(os.path.normpath(os.path.join(str(ROOT), source)))
    seen, pending, newest = {start}, [start], 0.0
    while pending:
        path = pending.pop()
        newest = max(newest, _mtime(path) or 0.0)
        for included in _includes(path):
            if included not in seen:
                seen.add(included)
                pending.append(included)
    return newest
