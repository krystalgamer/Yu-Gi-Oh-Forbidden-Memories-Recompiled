"""images.py: one reader for every imported picture (PNG always, JPEG, BMP,
WebP and GIF with Pillow), and no import dialog left offering PNG alone.

The sample pictures are made here with Pillow, so these tests skip with a
message where it is not installed; the dialog check runs everywhere (it reads
the editor's source, no Tk needed).

    python -m unittest discover -s tools/pc/fm_editor/tests -t tools/pc
"""
import io
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from fm_editor import images, pngio
from fm_editor.pngio import Image

try:
    from PIL import Image as PilImage
except ImportError:     # the editor runs without it: PNG only
    PilImage = None

EDITOR = Path(images.__file__).resolve().parent
WITHOUT_PILLOW = "Pillow is not installed: the other picture formats cannot be tested"


def made(path: Path, size=(8, 6), color=(200, 30, 40), mode="RGB", fmt=None, **options) -> Path:
    """A picture at `path`, in the format of its extension or `fmt`."""
    PilImage.new(mode, size, color).save(path, fmt, **options)
    return path


class NoPillowTest(unittest.TestCase):
    """What the editor does without Pillow: PNG as before, the rest a message."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def without(self):
        return mock.patch.object(images, "pillow", return_value=None)

    def test_png_still_read(self):
        image = pngio.Image(3, 2, bytes((10, 20, 30, 255)) * 6)
        path = self.folder / "a.png"
        pngio.write(path, image)
        with self.without():
            self.assertEqual(images.read(path), image)

    def test_other_format_names_pillow(self):
        data = b"\xff\xd8\xff\xe0" + b"\x00" * 40
        with self.without():
            with self.assertRaises(pngio.PngError) as caught:
                images.decode(data)
        self.assertIn("Pillow", str(caught.exception))
        self.assertIn("JPG", str(caught.exception))
        self.assertNotIsInstance(caught.exception, AttributeError)

    def test_filetypes_offer_png_only(self):
        with self.without():
            self.assertEqual(images.extensions(), (".png",))
            self.assertEqual(images.filetypes()[0], ("PNG images", "*.png"))
            self.assertFalse(images.available())

    def test_not_a_picture(self):
        with self.without():
            with self.assertRaises(pngio.PngError):
                images.decode(b"hello there")
        with self.assertRaises(pngio.PngError):
            images.decode(b"hello there")

    def test_find_looks_for_the_other_extensions_all_the_same(self):
        # So choosing a mod's .jpg without Pillow says why it cannot be read.
        (self.folder / "sprites-p0.jpg").write_bytes(b"")
        self.assertEqual(images.find(self.folder, "sprites-p0.png"), self.folder / "sprites-p0.jpg")
        (self.folder / "sprites-p0.png").write_bytes(b"")
        self.assertEqual(images.find(self.folder, "sprites-p0.png"), self.folder / "sprites-p0.png")
        self.assertIsNone(images.find(self.folder, "missing.png"))


@unittest.skipIf(PilImage is None, WITHOUT_PILLOW)
class ReadTest(unittest.TestCase):
    """Every format the reader takes, and what it makes of a bad file."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def read(self, name, **options):
        return images.read(made(self.folder / name, **options))

    def test_each_format(self):
        for name, fmt in (("a.jpg", "JPEG"), ("a.bmp", "BMP"), ("a.webp", "WEBP"), ("a.gif", "GIF")):
            image = self.read(name, fmt=fmt)
            self.assertEqual(image.size, (8, 6), name)
            self.assertEqual(image.pixel(1, 1)[3], 255, name)     # opaque: no alpha in the format
            for channel, want in zip(image.pixel(1, 1)[:3], (200, 30, 40)):
                self.assertAlmostEqual(channel, want, delta=6, msg=name)

    def test_phone_jpeg_with_more_pictures(self):
        # A phone's .jpg with a depth or HDR map after the photo is an MPO to Pillow: the first picture is it.
        path = self.folder / "phone.jpg"
        first, second = (PilImage.new("RGB", (8, 6), color) for color in ((200, 30, 40), (0, 0, 0)))
        first.save(path, "MPO", save_all=True, append_images=[second])
        with PilImage.open(path) as picture:
            self.assertEqual(picture.format, "MPO")
        image = images.read(path)
        self.assertEqual(image.size, (8, 6))
        self.assertAlmostEqual(image.pixel(1, 1)[0], 200, delta=6)

    def test_png_is_pngios(self):
        data = pngio.encode(Image(2, 2, bytes((1, 2, 3, 4)) * 4))
        path = self.folder / "a.png"
        path.write_bytes(data)
        self.assertEqual(images.read(path), pngio.decode(data))

    def test_misnamed_read_by_content(self):
        # A .png that is a JPEG, and a .jpg that is a PNG.
        made(self.folder / "really-jpeg.png", fmt="JPEG")
        self.assertEqual(images.read(self.folder / "really-jpeg.png").size, (8, 6))
        pngio.write(self.folder / "really-png.jpg", Image(5, 3, bytes((9, 8, 7, 255)) * 15))
        self.assertEqual(images.read(self.folder / "really-png.jpg").size, (5, 3))
        self.assertEqual(images.kind((self.folder / "really-png.jpg").read_bytes()), "PNG")

    def test_greyscale_and_palette(self):
        grey = images.read(made(self.folder / "g.png", color=128, mode="L", fmt="PNG"))
        self.assertEqual(grey.pixel(0, 0), (128, 128, 128, 255))
        palette = images.read(made(self.folder / "p.gif", color=(1, 2, 3), mode="P", fmt="GIF"))
        self.assertEqual(palette.size, (8, 6))

    def test_cmyk(self):
        image = images.read(made(self.folder / "c.jpg", color=(0, 0, 0, 0), mode="CMYK", fmt="JPEG"))
        self.assertEqual(image.size, (8, 6))
        self.assertEqual(image.pixel(0, 0), (255, 255, 255, 255))

    def test_transparency_kept(self):
        image = images.read(made(self.folder / "t.png", color=(10, 20, 30, 0), mode="RGBA", fmt="PNG"))
        self.assertEqual(image.pixel(0, 0), (10, 20, 30, 0))
        webp = images.read(made(self.folder / "t.webp", color=(10, 20, 30, 0), mode="RGBA", fmt="WEBP"))
        self.assertEqual(webp.pixel(0, 0)[3], 0)

    def test_exif_orientation(self):
        # A 8x6 picture stored as 6x8, turned upright by its EXIF tag 6.
        path = self.folder / "o.jpg"
        picture = PilImage.new("RGB", (8, 6), (50, 60, 70))
        exif = PilImage.Exif()
        exif[0x0112] = 6
        picture.save(path, "JPEG", exif=exif)
        self.assertEqual(images.read(path).size, (6, 8))

    def test_first_frame_of_an_animation(self):
        frames = [PilImage.new("RGB", (4, 4), (255, 0, 0)), PilImage.new("RGB", (4, 4), (0, 0, 255))]
        path = self.folder / "anim.gif"
        frames[0].save(path, "GIF", save_all=True, append_images=frames[1:])
        self.assertEqual(images.read(path).pixel(0, 0)[:3], (255, 0, 0))
        webp = self.folder / "anim.webp"
        frames[0].save(webp, "WEBP", save_all=True, append_images=frames[1:])
        self.assertEqual(images.read(webp).size, (4, 4))

    def test_too_large(self):
        path = made(self.folder / "a.jpg")
        with mock.patch.object(images, "MOST_PIXELS", 10):
            with self.assertRaises(pngio.PngError) as caught:
                images.read(path)
        self.assertIn("too large", str(caught.exception))

    def test_decompression_bomb(self):
        # A PNG header saying 20000 x 20000: Pillow's own limit stops it too.
        import struct
        import zlib

        def chunk(kind, body):
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)
        data = (pngio.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 20000, 20000, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(b"\x00" * 1000)) + chunk(b"IEND", b""))
        self.assertEqual(images.kind(data), "PNG")      # pngio reads it: its limit is its own
        with self.assertRaises(pngio.PngError) as caught:
            pngio.decode(data)
        self.assertIn("too large", str(caught.exception))

    def test_truncated(self):
        path = made(self.folder / "a.jpg", size=(200, 150))
        data = path.read_bytes()
        cut = self.folder / "cut.jpg"
        cut.write_bytes(data[:len(data) // 2])
        with self.assertRaises(pngio.PngError) as caught:
            images.read(cut)
        self.assertNotIsInstance(caught.exception, OSError)
        self.assertIn("JPG", str(caught.exception))

    def test_no_traceback_shown(self):
        # Every failure is a PngError, which the importers' handlers catch.
        broken = self.folder / "broken.webp"
        broken.write_bytes(b"RIFF\x00\x00\x00\x00WEBP" + b"\x00" * 20)
        with self.assertRaises(pngio.PngError):
            images.read(broken)

    def test_read_png_converts(self):
        jpeg = made(self.folder / "a.jpg", fmt="JPEG")
        data = images.read_png(jpeg)
        self.assertEqual(images.kind(data), "PNG")
        self.assertEqual(pngio.decode(data).size, (8, 6))
        png = self.folder / "a.png"
        pngio.write(png, Image(2, 2, bytes((1, 2, 3, 255)) * 4))
        self.assertEqual(images.read_png(png), png.read_bytes())     # a PNG kept as it is
        bad = self.folder / "bad.png"
        bad.write_bytes(b"not a png")
        with self.assertRaises(pngio.PngError):
            images.read_png(bad)

    def test_a_png_is_kept_byte_for_byte(self):
        # With Pillow installed a chosen PNG must still enter the mod as the
        # very bytes the user picked: never re-encoded.
        png = self.folder / "chosen.png"
        pngio.write(png, Image(3, 2, bytes((9, 8, 7, 6)) * 6))
        original = png.read_bytes()
        self.assertEqual(images.read_png(png), original)
        self.assertEqual(pngio.encode(images.read(png)), original)   # read and re-encoding gives the same

    def test_the_embedded_samples(self):
        # What the shipped editor's self-check decodes (fm-editor pictures):
        # one tiny picture of each format.
        import base64
        self.assertEqual(set(images.SAMPLES), {"PNG", "JPEG", "BMP", "WebP", "GIF"})
        for name, data in images.SAMPLES.items():
            with self.subTest(name):
                self.assertEqual(images.decode(base64.b64decode(data)).size, (2, 2))

    def test_filetypes_with_pillow(self):
        self.assertTrue(images.available())
        label, patterns = images.filetypes()[0]
        self.assertEqual(label, "Images")
        for extension in (".png", ".jpg", ".jpeg", ".bmp", ".webp", ".gif"):
            self.assertIn("*" + extension, patterns.split())
        self.assertIn(".jpg", images.extensions())


def open_calls(text):
    """(line, call) of every askopenfilename(...) the editor calls, with its
    arguments up to the closing parenthesis (they span several lines)."""
    out = []
    for match in re.finditer(r"(?<!def )askopenfilename\(", text):
        depth, at = 1, match.end()
        while at < len(text) and depth:
            depth += {"(": 1, ")": -1}.get(text[at], 0)
            at += 1
        line = text.count(chr(10), 0, match.start()) + 1
        out.append((line, text[match.end():at - 1]))
    return out


class ImportDialogsTest(unittest.TestCase):
    """No dialog that imports a picture asks for PNG only: each goes through
    images.filetypes() (or a folder chooser), and reads it with
    images.read/read_png. The mod's own files stay PNG-only."""

    # The tabs that take a picture from the user.
    PICTURES = {"art_tab.py", "map_tab.py", "packs_tab.py", "duelists_tab.py", "guardian_stars_tab.py",
                "bust_view.py", "tower_tab.py", "ui_tab.py", "ui_board.py",
                "ui_frames.py", "variants_tab.py"}

    def source(self):
        return {path.name: path.read_text(encoding="utf-8", errors="replace")
                for path in EDITOR.glob("*.py")}

    def test_no_open_dialog_lists_only_png(self):
        bad = []
        for name, text in self.source().items():
            for line, call in open_calls(text):
                kinds = re.findall(r"filetypes=(\[[^\]]*\]|\w+\.\w+\()", call)
                if not kinds:
                    bad.append(f"{name}:{line}: no filetypes")
                for kind in kinds:
                    if kind.startswith("[") and "png" in kind.lower():
                        bad.append(f"{name}:{line}: {kind}")
        self.assertEqual(bad, [])

    def test_picture_dialogs_offer_images_filetypes(self):
        seen = set()
        for name, text in self.source().items():
            for line, call in open_calls(text):
                if "images.filetypes()" in call:
                    seen.add(name)
                elif name in self.PICTURES and '("Fonts"' not in call:    # (the name's font)
                    self.fail(f"{name}:{line}: a picture dialog without images.filetypes()")
        self.assertEqual(seen, self.PICTURES)

    def test_every_picture_import_reads_through_images(self):
        importers = {"art_tab.py": "images.read(", "map_tab.py": "images.read(",
                     "packs_tab.py": "images.read(", "duelists_tab.py": "images.read_png(",
                     "guardian_stars_tab.py": "images.read_png(", "bust_view.py": "images.read_png(",
                     "tower_tab.py": "images.read_png(", "ui_tab.py": "images.read_png(",
                     "ui_board.py": "images.read("}
        sources = self.source()
        for name, reader in importers.items():
            with self.subTest(name):
                self.assertIn(reader, sources[name])

    def test_the_build_pins_the_same_pillow(self):
        # build_exe.py ships images.PILLOW, and its hook keeps the editor's
        # formats: the two files must agree.
        from fm_editor import build_exe
        self.assertEqual(build_exe.PILLOW, images.PILLOW)
        self.assertIn("PngImagePlugin", build_exe.PILLOW_PLUGINS)
        for plugin in ("JpegImagePlugin", "BmpImagePlugin", "WebPImagePlugin", "GifImagePlugin"):
            self.assertIn(plugin, build_exe.PILLOW_PLUGINS)
        for plugin in ("AvifImagePlugin", "TiffImagePlugin", "Jpeg2KImagePlugin"):
            self.assertNotIn(plugin, build_exe.PILLOW_PLUGINS)
        self.assertIn("PIL.ImageTk", build_exe.PILLOW_EXCLUDES)

    def test_nothing_is_both_kept_and_excluded(self):
        # PIL.ImageMath was in both once: --exclude-module won over the hook's
        # hidden import, GifImagePlugin failed to import, and Pillow quietly
        # went on without it ("cannot identify image file").
        from fm_editor import build_exe
        kept = {name.split(".")[-1] for name in build_exe.PILLOW_MODULES}
        kept |= {name.removesuffix("ImagePlugin") + "ImagePlugin" for name in build_exe.PILLOW_PLUGINS}
        excluded = {name.split(".")[-1] for name in build_exe.PILLOW_EXCLUDES}
        self.assertEqual(kept & excluded, set())

    @unittest.skipIf(PilImage is None, WITHOUT_PILLOW)
    def test_kept_plugins_import_nothing_excluded(self):
        # What a kept plugin imports at its top level must not be excluded
        # (an import inside a function can be: it only fails when called).
        import ast
        from fm_editor import build_exe
        excluded = {name.split(".")[-1] for name in build_exe.PILLOW_EXCLUDES}
        package = Path(__import__("PIL").__file__).parent
        for plugin in ("PngImagePlugin", "JpegImagePlugin", "MpoImagePlugin", "BmpImagePlugin",
                       "WebPImagePlugin", "GifImagePlugin", *build_exe.PILLOW_MODULES):
            path = package / f"{plugin}.py"
            if not path.exists():
                continue
            tree = ast.parse(path.read_text(encoding="utf-8"))
            for node in tree.body:            # top level only
                imported = []
                if isinstance(node, ast.ImportFrom) and node.level == 1:
                    imported = [alias.name for alias in node.names]
                elif isinstance(node, ast.Import):
                    imported = [alias.name.split(".")[-1] for alias in node.names if alias.name.startswith("PIL.")]
                for name in imported:
                    with self.subTest(plugin=plugin, imports=name):
                        self.assertNotIn(name, excluded)

    def test_mod_files_still_png_only(self):
        # A mod's own pictures are read with pngio (a JPEG in a mod is the
        # game's error), never converted on the way in.
        sources = self.source()
        for name in ("board_art.py", "map_art.py", "art.py"):
            with self.subTest(name):
                self.assertIn("pngio.read(", sources[name])


if __name__ == "__main__":
    unittest.main()
