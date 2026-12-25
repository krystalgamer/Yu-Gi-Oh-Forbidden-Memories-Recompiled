package org.yfmredecomp.game;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Matrix;
import android.media.ExifInterface;
import android.net.Uri;
import android.os.Build;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.OutputStream;
import java.io.Closeable;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

/**
 * A picture the modder chose, made a PNG for the mod (Platform_FetchPicture,
 * src/pc/platform/android.c).
 *
 * The document is opened once and read into memory (at most 32 MiB + 1): a
 * PNG is handed over as it is, anything else (JPEG, WebP, HEIC) is decoded,
 * turned the way its EXIF says, and compressed to PNG. No permission is
 * needed: the picker has already given the right to read the document.
 */
public final class PictureFile {
    /** The most a picture may be: 32 MiB, as PICTURE_IMPORT_BYTES. */
    private static final int MOST = 32 * 1024 * 1024;
    /** And the most a side after decoding. */
    private static final int SIDE = 2048;

    private PictureFile() {
    }

    /**
     * Writes the picture `uri` (a content:// URI or a path) into `path` as a
     * PNG: "" when it was written, else why in a few plain words.
     */
    public static String toPng(Context context, String uri, String path) {
        try {
            return convert(context, uri, path);
        } catch (OutOfMemoryError e) {
            remove(path);
            return "the picture is too large for this phone";
        }
    }

    private static String convert(Context context, String uri, String path) {
        byte[] bytes;
        InputStream in = null;
        try {
            in = uri.startsWith("content://") ? context.getContentResolver().openInputStream(Uri.parse(uri))
                                             : new FileInputStream(uri);
            if (in == null) return "the picture could not be read";
            ByteArrayOutputStream held = new ByteArrayOutputStream();
            byte[] buffer = new byte[1 << 16];
            int got;
            while ((got = in.read(buffer, 0, Math.min(buffer.length, MOST + 1 - held.size()))) > 0) {
                held.write(buffer, 0, got);
                if (held.size() > MOST) return "the picture is larger than 32 MB";
            }
            bytes = held.toByteArray();
        } catch (IOException e) {
            return "the picture could not be read";
        } catch (RuntimeException e) { /* a URI no provider takes, or no right to read it */
            return "the picture could not be read";
        } finally {
            close(in);
        }
        if (bytes.length == 0) return "the picture could not be read";
        /* Bytes that start as a PNG does are a PNG already. */
        if (isPng(bytes)) return write(path, bytes);
        return asPng(bytes, path);
    }

    private static boolean isPng(byte[] bytes) {
        return bytes.length > 8 && (bytes[0] & 0xff) == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G'
                && bytes[4] == 0x0d && bytes[5] == 0x0a && bytes[6] == 0x1a && bytes[7] == 0x0a;
    }

    private static String asPng(byte[] bytes, String path) {
        BitmapFactory.Options bounds = new BitmapFactory.Options();
        bounds.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(bytes, 0, bytes.length, bounds);
        if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return "that is no picture";
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inSampleSize = sampleFor(bounds.outWidth, bounds.outHeight);
        options.inPreferredConfig = Bitmap.Config.ARGB_8888;
        Bitmap bitmap = BitmapFactory.decodeByteArray(bytes, 0, bytes.length, options);
        if (bitmap == null) return "that is no picture";
        bitmap = turned(bitmap, exifTurn(bytes));
        OutputStream out = null;
        try {
            out = new FileOutputStream(path);
            if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) {
                remove(path);
                return "there is no room to copy it";
            }
            out.flush();
            return "";
        } catch (IOException e) {
            remove(path);
            return "there is no room to copy it";
        } finally {
            close(out);
            bitmap.recycle();
        }
    }

    /** The smallest power of two that takes no side over SIDE. */
    private static int sampleFor(int width, int height) {
        int sample = 1;
        while (width / sample > SIDE || height / sample > SIDE) sample *= 2;
        return sample;
    }

    /**
     * The degrees a JPEG's EXIF asks for, when this Android version can read EXIF from memory (24 and up). Of a JPEG
     * alone: BitmapFactory leaves its turn to the caller, and has turned a HEIC already.
     */
    private static int exifTurn(byte[] bytes) {
        boolean jpeg = bytes.length > 2 && (bytes[0] & 0xff) == 0xff && (bytes[1] & 0xff) == 0xd8;
        if (!jpeg || Build.VERSION.SDK_INT < 24) return 0;
        try {
            ExifInterface exif = new ExifInterface(new ByteArrayInputStream(bytes));
            switch (exif.getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)) {
                case ExifInterface.ORIENTATION_ROTATE_90:
                    return 90;
                case ExifInterface.ORIENTATION_ROTATE_180:
                    return 180;
                case ExifInterface.ORIENTATION_ROTATE_270:
                    return 270;
                default:
                    return 0;
            }
        } catch (IOException e) { /* no EXIF, or none this can read: as it is */
            return 0;
        } catch (RuntimeException e) {
            return 0;
        }
    }

    private static Bitmap turned(Bitmap bitmap, int degrees) {
        if (degrees == 0) return bitmap;
        Matrix matrix = new Matrix();
        matrix.postRotate(degrees);
        Bitmap turned = Bitmap.createBitmap(bitmap, 0, 0, bitmap.getWidth(), bitmap.getHeight(), matrix, true);
        if (turned != bitmap) bitmap.recycle();
        return turned;
    }

    private static String write(String path, byte[] bytes) {
        OutputStream out = null;
        try {
            out = new FileOutputStream(path);
            out.write(bytes);
            out.flush();
            return "";
        } catch (IOException e) {
            remove(path);
            return "there is no room to copy it";
        } finally {
            close(out);
        }
    }

    private static void close(Closeable stream) {
        if (stream == null) return;
        try {
            stream.close();
        } catch (IOException e) { /* nothing more to do */
        }
    }

    /** A half written file is no picture: removed. */
    private static void remove(String path) {
        if (path != null) new File(path).delete();
    }
}
