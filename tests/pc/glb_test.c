/* src/pc/models/glb.c: a small .glb made here, which it takes, and what it makes of it; the same with one thing wrong at a time,
 * which it names; then with any byte or number changed to anything, where it has to come back with a sound scene or none (the
 * sanitizers' builds see where it reads). `glb_test ROUNDS [SEED]` does more of the last. */
#include "pc/models/glb.h"
#include <math.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(what) do { if (!(what)) { printf("%d: %s\n", __LINE__, #what); failures++; } } while (0)

/* Two nodes, one in the other, and in the inner one a square of two triangles with an image of 4 x 2. */
static const char *const base =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
    "\"nodes\":[{\"name\":\"top\",\"translation\":[1.5,0,-2e0],\"children\":[1]},{\"mesh\":0,\"scale\":[2,2,2]}],"
    "\"meshes\":[{\"name\":\"floor\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"COLOR_0\":3},\"indices\":4,\"material\":0}]}],"
    "\"materials\":[{\"name\":\"stone\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0.5,0,1],\"baseColorTexture\":{\"index\":0}},\"doubleSided\":true}],"
    "\"textures\":[{\"source\":0,\"sampler\":0}],\"samplers\":[{\"magFilter\":9728,\"wrapS\":33071}],"
    "\"images\":[{\"name\":\"wood\",\"bufferView\":5,\"mimeType\":\"image/png\"}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},"
    "{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},{\"bufferView\":3,\"componentType\":5121,\"normalized\":true,\"count\":4,\"type\":\"VEC4\"},"
    "{\"bufferView\":4,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":96,\"byteLength\":32},"
    "{\"buffer\":0,\"byteOffset\":128,\"byteLength\":16},{\"buffer\":0,\"byteOffset\":144,\"byteLength\":12},{\"buffer\":0,\"byteOffset\":156,\"byteLength\":%d}],"
    "\"buffers\":[{\"byteLength\":4096}]}";

static uint8_t data[1 << 16];
static int data_size, png_size;
static char json[1 << 22];
static uint8_t file[(1 << 22) + (1 << 16) + 64];
static char why[400];

static void make_data(void)
{
    static const float places[12] = {0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1}, normals[12] = {0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};
    static const float uvs[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    static const uint8_t colors[16] = {255, 255, 255, 255, 255, 0, 0, 255, 255, 255, 255, 128, 0, 0, 0, 255};
    static const uint16_t order[6] = {0, 2, 1, 0, 3, 2}; /* seen from above, the file's y up */
    static const uint8_t pixels[4 * 2 * 4] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 9, 9, 9, 9, 1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255};
    png_image png;
    png_alloc_size_t size = sizeof(data) - 156;
    memcpy(data, places, 48);
    memcpy(data + 48, normals, 48);
    memcpy(data + 96, uvs, 32);
    memcpy(data + 128, colors, 16);
    memcpy(data + 144, order, 12);
    memset(&png, 0, sizeof(png));
    png.version = PNG_IMAGE_VERSION;
    png.width = 4;
    png.height = 2;
    png.format = PNG_FORMAT_RGBA;
    CHECK(png_image_write_to_memory(&png, data + 156, &size, 0, pixels, 0, NULL));
    png_size = (int)size;
    data_size = (156 + png_size + 3) & ~3;
}

static void put(uint8_t *at, uint32_t word) { at[0] = (uint8_t)word, at[1] = (uint8_t)(word >> 8), at[2] = (uint8_t)(word >> 16), at[3] = (uint8_t)(word >> 24); }

/* The file with `text` for its JSON: its size. */
static size_t pack(const char *text)
{
    const size_t length = strlen(text), padded = (length + 3) & ~(size_t)3;
    size_t at = 20 + padded;
    put(file, 0x46546C67u);
    put(file + 4, 2);
    put(file + 12, (uint32_t)padded);
    put(file + 16, 0x4E4F534Au);
    memset(file + 20, ' ', padded);
    memcpy(file + 20, text, length);
    put(file + at, (uint32_t)data_size);
    put(file + at + 4, 0x004E4942u);
    memcpy(file + at + 8, data, (size_t)data_size);
    at += 8 + (size_t)data_size;
    put(file + 8, (uint32_t)at);
    return at;
}

/* From memory of its own size, so that the sanitizers see a byte too far. */
static GlbScene *read_of(size_t size)
{
    uint8_t *own = malloc(size ? size : 1);
    GlbScene *scene;
    memcpy(own, file, size);
    scene = Glb_Read(own, size, why, sizeof(why));
    free(own);
    return scene;
}

static void change(const char *from, const char *to)
{
    char *at = strstr(json, from);
    static char rest[1 << 22];
    if (!at) {
        printf("the test has no %s\n", from);
        failures++;
        return;
    }
    strcpy(rest, at + strlen(from));
    strcpy(at, to);
    strcat(json, rest);
}
static void fresh(void) { snprintf(json, sizeof(json), base, png_size); }

/* The scene with one thing changed: taken. */
static GlbScene *with(const char *from, const char *to)
{
    GlbScene *scene;
    fresh();
    if (from) change(from, to);
    scene = read_of(pack(json));
    if (!scene) {
        printf("with %s: %s\n", to ? to : "nothing changed", why);
        failures++;
    }
    return scene;
}

/* Refused, and `says` is in the reason. */
static void refused(const char *says)
{
    GlbScene *scene = read_of(pack(json));
    if (scene || !strstr(why, says)) {
        printf("wanted \"%s\", got %s\n", says, scene ? "a scene" : why);
        failures++;
    }
    Glb_Free(scene);
}
static void wrong(const char *says, const char *from, const char *to)
{
    fresh();
    change(from, to);
    refused(says);
}

/* Nothing in a scene leads out of it. */
static int sound(const GlbScene *s)
{
    int i, k;
    unsigned sum = 0;
    if (s->vertex_count < 1 || s->vertex_count > GLB_VERTICES_MOST || s->index_count < 3 || s->index_count > GLB_TRIANGLES_MOST * 3 || s->part_count < 1) return 0;
    for (i = 0; i < s->index_count; i++) if (s->indices[i] >= (uint32_t)s->vertex_count) return 0;
    for (i = 0; i < s->vertex_count; i++) {
        for (k = 0; k < 3; k++) if (!(s->places[i][k] >= -1e6f && s->places[i][k] <= 1e6f)) return 0;
        for (k = 0; k < 2; k++) if (!isfinite(s->looks[i].uv[k])) return 0;
    }
    for (i = 0; i < s->part_count; i++) {
        const GlbPart *p = &s->parts[i];
        if (p->first < 0 || p->count < 0 || p->count % 3 || p->first + p->count > s->index_count || p->material < 0 || p->material >= s->material_count) return 0;
        if (s->materials[p->material].image >= s->image_count) return 0;
        for (k = 0; k < 4; k++) if (!(s->materials[p->material].color[k] >= 0 && s->materials[p->material].color[k] <= 1)) return 0;
    }
    for (i = 0; i < s->image_count; i++) {
        if (s->images[i].w < 1 || s->images[i].h < 1 || s->images[i].w > GLB_IMAGE_SIDE || s->images[i].h > GLB_IMAGE_SIDE) return 0;
        for (k = 0; k < s->images[i].w * s->images[i].h * 4; k++) sum += s->images[i].rgba[k];
    }
    return strlen(s->left_out) < sizeof(s->left_out) && sum + 1;
}

static int close_to(float a, float b) { return fabsf(a - b) < 0.01f; }

static void taken(void)
{
    GlbScene *s = with(NULL, NULL);
    int i;
    if (!s) return;
    CHECK(sound(s) && s->vertex_count == 4 && s->index_count == 6 && s->part_count == 1 && s->image_count == 1 && !s->left_out[0]);
    /* vertex 2: (1, 0, 1) * 2 + (1.5, 0, -2) = (3.5, 0, 0) metres */
    CHECK(close_to(s->places[2][0], 350) && close_to(s->places[2][1], 0) && close_to(s->places[2][2], 0));
    CHECK(close_to(s->places[0][0], 150) && close_to(s->places[0][2], 200));
    CHECK(close_to(s->low[0], 150) && close_to(s->high[0], 350) && close_to(s->low[2], 0) && close_to(s->high[2], 200));
    CHECK(close_to(s->parts[0].centre[0], 250) && close_to(s->parts[0].centre[2], 100));
    CHECK(s->looks[0].normal[1] == -127 && s->looks[0].normal[0] == 0);
    CHECK(s->indices[1] == 2 && s->indices[2] == 1);
    CHECK(close_to(s->materials[0].color[0], 1) && close_to(s->materials[0].color[1], 0.735f) && close_to(s->materials[0].color[2], 0));
    CHECK(s->materials[0].two_sided && s->materials[0].nearest && s->materials[0].wrap[0] == GLB_CLAMP && s->materials[0].wrap[1] == GLB_REPEAT);
    CHECK(s->looks[1].color[1] == 0 && s->looks[2].color[3] == 128 && close_to(s->looks[2].uv[1], 1));
    CHECK(s->images[0].w == 4 && s->images[0].h == 2 && s->images[0].rgba[0] == 255 && s->images[0].rgba[16] == 1);
    Glb_Free(s);

    if ((s = with("\"scale\":[2,2,2]", "\"scale\":[-2,2,2]")) != NULL) { /* mirrored: the triangles turned back, the normals still up */
        CHECK(s->indices[1] == 1 && s->indices[2] == 2 && s->indices[4] == 2 && s->indices[5] == 3 && s->looks[0].normal[1] == -127 && close_to(s->low[0], -50));
        Glb_Free(s);
    }
    if ((s = with("\"scale\":[2,2,2]", "\"rotation\":[0,0,0.7071068,0.7071068]")) != NULL) { /* a quarter turn: x up */
        CHECK(close_to(s->places[1][0], 150) && close_to(s->places[1][1], -100) && s->looks[0].normal[0] == -127);
        Glb_Free(s);
    }
    if ((s = with("\"scale\":[2,2,2]", "\"matrix\":[1,0,0,0, 0,1,0,0, 0,0,1,0, 0,3,0,1]")) != NULL) {
        CHECK(close_to(s->places[0][1], -300));
        Glb_Free(s);
    }
    if ((s = with("\"NORMAL\":1,", "")) != NULL) { /* made from the triangles */
        CHECK(s->looks[0].normal[1] == -127 && s->looks[3].normal[1] == -127);
        Glb_Free(s);
    }
    if ((s = with("\"indices\":4,", "")) != NULL) { /* in order, and what is no triangle left */
        CHECK(s->index_count == 3 && s->indices[2] == 2);
        Glb_Free(s);
    }
    if ((s = with("\"material\":0", "\"mode\":4")) != NULL) {
        CHECK(s->materials[s->parts[0].material].image == -1 && close_to(s->materials[s->parts[0].material].color[1], 1) && !s->image_count);
        Glb_Free(s);
    }
    if ((s = with("\"index\":0}", "\"index\":0,\"extensions\":{\"KHR_texture_transform\":{\"offset\":[0.5,0],\"scale\":[4,2]}}}")) != NULL) {
        CHECK(close_to(s->looks[2].uv[0], 4.5f) && close_to(s->looks[2].uv[1], 2));
        Glb_Free(s);
    }
    if ((s = with("\"asset\"", "\"extensionsRequired\":[\"KHR_materials_unlit\"],\"animations\":[{}],\"asset\"")) != NULL) {
        CHECK(strstr(s->left_out, "animations"));
        Glb_Free(s);
    }
    if ((s = with("\"mesh\":0", "\"mesh\":0,\"skin\":0")) != NULL) {
        CHECK(strstr(s->left_out, "skeleton"));
        Glb_Free(s);
    }
    if ((s = with("\"doubleSided\":true", "\"normalTexture\":{\"index\":0},\"emissiveFactor\":[0,1,0],\"extensions\":{\"KHR_materials_unlit\":{}}")) != NULL) {
        CHECK(strstr(s->left_out, "normal") && strstr(s->left_out, "give off") && s->materials[0].unlit && !s->materials[0].two_sided);
        Glb_Free(s);
    }
    /* What blends comes last, each primitive a part of its own; the opaque ones of one material are one part. */
    fresh();
    change("\"materials\":[", "\"materials\":[{\"alphaMode\":\"BLEND\"},");
    change("\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"COLOR_0\":3},\"indices\":4,\"material\":0}]",
           "\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":4,\"material\":0},{\"attributes\":{\"POSITION\":0},\"indices\":4,\"material\":1},"
           "{\"attributes\":{\"POSITION\":0},\"material\":0},{\"attributes\":{\"POSITION\":0},\"indices\":4,\"material\":1},{\"attributes\":{\"POSITION\":0},\"mode\":1}]");
    if ((s = read_of(pack(json))) != NULL) {
        CHECK(sound(s) && s->part_count == 3 && s->parts[0].material == 1 && s->parts[0].count == 12 && s->parts[1].material == 0 && s->parts[2].count == 3);
        CHECK(s->materials[0].alpha == GLB_BLEND && strstr(s->left_out, "lines"));
        for (i = 0; i < 6; i++) CHECK(s->indices[i] < 4 && s->indices[6 + i] >= 4 && s->indices[6 + i] < 8);
    } else {
        printf("two materials: %s\n", why);
        failures++;
    }
    Glb_Free(s);
}

static void broken(void)
{
    size_t size;
    int i;
    wrong("not glTF 2.0", "\"2.0\"", "\"1.0\"");
    wrong("needs the extension KHR_draco_mesh_compression", "\"asset\"", "\"extensionsRequired\":[\"KHR_draco_mesh_compression\"],\"asset\"");
    wrong("needs the extension KHR_texture_basisu", "\"asset\"", "\"extensionsRequired\":[\"KHR_texture_basisu\"],\"asset\"");
    wrong("Compression", "\"indices\":4", "\"extensions\":{\"KHR_draco_mesh_compression\":{}},\"indices\":4");
    wrong("sparse", "\"count\":6", "\"sparse\":{},\"count\":6");
    wrong("reads past", "\"count\":6", "\"count\":7");
    wrong("reads past", "\"componentType\":5123", "\"componentType\":5125");
    wrong("reads past", "\"count\":4,\"type\":\"VEC3\"", "\"byteOffset\":4,\"count\":4,\"type\":\"VEC3\"");
    wrong("reads past", "\"count\":4,\"type\":\"VEC3\"", "\"count\":60000000,\"type\":\"VEC3\"");
    wrong("outside the file", "\"byteOffset\":156", "\"byteOffset\":5000");
    wrong("outside the file", "\"byteLength\":48", "\"byteLength\":-48");
    wrong("own binary part", "\"buffer\":0", "\"buffer\":1");
    wrong("no known kind", "\"componentType\":5126", "\"componentType\":5127");
    wrong("reads past its data", "\"VEC3\"", "\"MAT4\"");
    wrong("no whole numbers", "\"componentType\":5123", "\"componentType\":5122");
    wrong("not three numbers", "\"type\":\"VEC3\"", "\"type\":\"VEC2\"");
    wrong("do not go with", "\"NORMAL\":1", "\"NORMAL\":2");
    wrong("accessor 9", "\"POSITION\":0", "\"POSITION\":9");
    wrong("mesh 3", "\"mesh\":0", "\"mesh\":3");
    wrong("floor) has a material", "\"material\":0", "\"material\":1");
    wrong("node 7", "\"children\":[1]", "\"children\":[7]");
    wrong("twice", "\"children\":[1]", "\"children\":[1,1]");
    wrong("twice", "\"mesh\":0", "\"mesh\":0,\"children\":[0]");
    wrong("no sound place", "\"scale\":[2,2,2]", "\"scale\":[2,2]");
    wrong("no sound place", "\"scale\":[2,2,2]", "\"rotation\":[0,0,0,0]");
    wrong("no sound place", "\"scale\":[2,2,2]", "\"scale\":[2,2,1e999]");
    wrong("metres away", "\"scale\":[2,2,2]", "\"scale\":[2,2,1e9]");
    wrong("stone) has no sound colour", "[1,0.5,0,1]", "[1,0.5,0]");
    wrong("alphaMode", "\"doubleSided\":true", "\"alphaMode\":\"GLASS\"");
    wrong("a texture that the file does not", "\"index\":0", "\"index\":1");
    wrong("no PNG image", "\"source\":0,", "");
    wrong("image 4", "\"source\":0", "\"source\":4");
    wrong("a sampler", "\"sampler\":0", "\"sampler\":2");
    wrong("wood) is in a file of its own", "\"bufferView\":5", "\"uri\":\"wood.png\"");
    wrong("wood) is no PNG", "\"bufferView\":5", "\"bufferView\":3");
    wrong("no triangles", "\"scene\":0", "\"scene\":1");
    wrong("no triangles", "\"material\":0", "\"mode\":1");
    wrong("JSON is broken", "\"scene\":0,", "\"scene\":0,,");
    wrong("JSON is broken", "\"scene\":0", "\"scene\" 0");
    fresh();
    for (i = 0; i < 70; i++) strcpy(json + i, "[");
    refused("nested too deep");
    /* One small mesh in very many nodes: no memory is asked for before the limits. */
    fresh();
    change("\"nodes\":[0]", "\"nodes\":[0,2");
    size = strlen(json);
    {
        static char many[1 << 21];
        size_t at = 0;
        char *tail = strstr(json, "}],\"nodes\"");
        for (i = 3; i < 20002; i++) at += (size_t)sprintf(many + at, ",%d", i);
        strcpy(many + at, "]");
        strcat(many, tail);
        strcpy(tail, many);
        at = 0;
        for (i = 2; i < 20002; i++) at += (size_t)sprintf(many + at, "{\"mesh\":0},");
        tail = strstr(json, "\"nodes\":[{") + 9;
        strcat(many, tail);
        strcpy(tail, many);
    }
    refused("more than 16384 objects");
    /* The images: what is no PNG by its first bytes, and one that says it is enormous. */
    fresh();
    size = pack(json);
    {
        uint8_t *image = file + size - data_size + 156, kept[24];
        memcpy(kept, image, sizeof(kept));
        image[0] = 0xFF, image[1] = 0xD8;
        CHECK(!read_of(size) && strstr(why, "wood) is a JPEG"));
        memcpy(image, "RIFF1234WEBP", 12);
        CHECK(!read_of(size) && strstr(why, "wood) is a WebP"));
        memcpy(image, kept, sizeof(kept));
        image[18] = 0x7F; /* the width; the checksum is wrong then, too */
        CHECK(!read_of(size));
    }
    size = pack(json);
    for (i = 0; i < (int)size; i += i < 64 ? 1 : 97) {
        GlbScene *s = read_of((size_t)i);
        CHECK(!s); /* cut short anywhere */
        Glb_Free(s);
    }
    file[4] = 1;
    CHECK(!read_of(size) && strstr(why, "glTF 1"));
    file[0] = 'x';
    CHECK(!read_of(size) && strstr(why, "no .glb"));
    CHECK(!Glb_Read(file, size, NULL, 0)); /* nobody asked why */
}

/* An image of the test's in the place of the file's own: `row` gives each row's grey. */
static void image_of(int w, int h, const uint8_t *row)
{
    png_image png;
    png_alloc_size_t size = sizeof(data) - 156;
    uint8_t *pixels = malloc((size_t)w * (size_t)h);
    int y;
    for (y = 0; y < h; y++) memset(pixels + (size_t)y * (size_t)w, row ? row[y] : 0, (size_t)w);
    memset(&png, 0, sizeof(png));
    png.version = PNG_IMAGE_VERSION;
    png.width = (png_uint_32)w;
    png.height = (png_uint_32)h;
    png.format = PNG_FORMAT_GRAY;
    CHECK(png_image_write_to_memory(&png, data + 156, &size, 0, pixels, 0, NULL));
    free(pixels);
    png_size = (int)size;
    data_size = (156 + png_size + 3) & ~3;
}

/* What no other case comes to: the limits of images and vertices, places that are none, and the sums on an image and its coordinates. */
static void at_the_edges(void)
{
    static const uint8_t rows[4] = {10, 30, 110, 130};
    static const float nowhere[] = {NAN, INFINITY, -INFINITY, 2e4f};
    char text[4096], *many;
    GlbScene *s;
    size_t i;
    /* A view that begins in the binary part and ends past it. */
    fresh();
    snprintf(text, sizeof(text), "\"byteOffset\":%d,\"byteLength\":12", data_size - 4);
    change("\"byteOffset\":144,\"byteLength\":12", text);
    refused("outside the file");
    for (i = 0; i < sizeof(nowhere) / sizeof(nowhere[0]); i++) {
        memcpy(data + 12, &nowhere[i], 4);
        fresh();
        refused("metres away, or nowhere");
    }
    make_data();
    if ((s = with("\"index\":0}", "\"index\":0,\"extensions\":{\"KHR_texture_transform\":{\"rotation\":1.5707963}}}")) != NULL) {
        CHECK(close_to(s->looks[1].uv[0], 0) && close_to(s->looks[1].uv[1], -1) && close_to(s->looks[3].uv[0], 1) && close_to(s->looks[3].uv[1], 0));
        Glb_Free(s);
    }
    if ((s = with("\"material\":0}]", "\"material\":0},{\"attributes\":{\"POSITION\":0},\"mode\":5}]")) != NULL) {
        CHECK(strstr(s->left_out, "strips and fans") && !strstr(s->left_out, "lines"));
        Glb_Free(s);
    }
    image_of(4096, 4, rows); /* halved: each pixel the mean of four */
    if ((s = with(NULL, NULL)) != NULL) {
        CHECK(s->images[0].w == 2048 && s->images[0].h == 2 && s->images[0].rgba[0] == 20 && s->images[0].rgba[2047 * 4] == 20);
        CHECK(s->images[0].rgba[2048 * 4] == 120 && s->images[0].rgba[4095 * 4 + 3] == 255 && strstr(s->left_out, "half the size"));
        Glb_Free(s);
    }
    image_of(4097, 1, NULL);
    fresh();
    refused("wood) is 4097 by 1 pixels");
    image_of(1, 4097, NULL);
    fresh();
    refused("wood) is 1 by 4097 pixels");
    /* Seventeen of 2048 x 2048, each a material's: the sixteen that fit are 256 MB. */
    image_of(2048, 2048, NULL);
    for (i = 16; i < 18; i++) {
        size_t k;
        char images[2048] = "", textures[1024] = "", materials[2048] = "", primitives[2048] = "";
        for (k = 0; k < i; k++) {
            sprintf(images + strlen(images), "%s{\"name\":\"i%d\",\"bufferView\":5}", k ? "," : "", (int)k);
            sprintf(textures + strlen(textures), "%s{\"source\":%d}", k ? "," : "", (int)k);
            sprintf(materials + strlen(materials), "%s{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":%d}}}", k ? "," : "", (int)k);
            sprintf(primitives + strlen(primitives), "%s{\"attributes\":{\"POSITION\":0},\"indices\":4,\"material\":%d}", k ? "," : "", (int)k);
        }
        fresh();
        snprintf(text, sizeof(text), "\"images\":[%s],\"ignored\":[", images);
        change("\"images\":[", text);
        snprintf(text, sizeof(text), "\"textures\":[%s],\"ignored2\":[", textures);
        change("\"textures\":[", text);
        snprintf(text, sizeof(text), "\"materials\":[%s],\"ignored3\":[", materials);
        change("\"materials\":[", text);
        snprintf(text, sizeof(text), "\"primitives\":[%s],\"ignored4\":[", primitives);
        change("\"primitives\":[", text);
        if (i == 17) refused("more than 256 MB together");
        else if ((s = read_of(pack(json))) != NULL) {
            CHECK(sound(s) && s->image_count == 16);
            Glb_Free(s);
        } else {
            printf("sixteen images of 2048: %s\n", why);
            failures++;
        }
    }
    /* Few triangles, and more vertices than are taken: 540 in a mesh that 15,001 nodes show. */
    make_data();
    memset(data + data_size, 0, 6480);
    fresh();
    snprintf(text, sizeof(text), "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":%d,\"byteLength\":6480},", data_size);
    change("\"bufferViews\":[", text);
    change("\"accessors\":[", "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":540,\"type\":\"VEC3\"},");
    change("{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,\"COLOR_0\":3},\"indices\":4,\"material\":0}", "{\"attributes\":{\"POSITION\":0}}");
    data_size += 6480;
    many = malloc(1 << 20);
    strcpy(many, "\"nodes\":[0");
    for (i = 1; i < 15001; i++) sprintf(strrchr(many, '\0'), ",%d", (int)i);
    change("\"nodes\":[0", many);
    strcpy(many, "\"nodes\":[{\"mesh\":0}");
    for (i = 1; i < 15001; i++) strcat(many + 11 * (i - 1), ",{\"mesh\":0}");
    strcat(many + 11 * 15000, "],\"ignored\":[");
    {
        char *at = strstr(json, "\"nodes\":[{");
        *at = 0;
        strcpy(many + strlen(many), at + 9);
        strcat(json, many);
    }
    free(many);
    refused("more than 8000000 vertices");
    make_data();
}

/* Each of the files below takes less than half a second, with the sanitizers on a busy machine some five; without the reader's limits they took minutes. */
#define IN_TIME (20 * CLOCKS_PER_SEC)

/* 64 images that are one PNG, of a pixel and eight megabytes of a chunk that means nothing: each would be read again. */
static void many_images(void)
{
    enum { LONG = 8 << 20 };
    uint8_t *own = malloc(20 + 65536 + 8 + LONG + 4096), *at = own + 20 + 65536 + 8;
    static const uint8_t pixel[4] = {1, 2, 3, 4};
    char *text = (char *)own + 20;
    png_image png;
    png_alloc_size_t size = 4096;
    size_t used = 0;
    GlbScene *s;
    clock_t began;
    int i;
    memset(own, 0, 20 + 65536 + 8 + LONG + 4096);
    memset(&png, 0, sizeof(png));
    png.version = PNG_IMAGE_VERSION;
    png.width = png.height = 1;
    png.format = PNG_FORMAT_RGBA;
    CHECK(png_image_write_to_memory(&png, at + 36, &size, 0, pixel, 0, NULL));
    memmove(at + 36 + 33 + 12 + LONG, at + 36 + 33, size - 33); /* after the head */
    memcpy(at + 36 + 33, "\0\x80\0\0prVt", 8);
    used += (size_t)sprintf(text, "{\"asset\":{\"version\":\"2.0\"},\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[");
    for (i = 0; i < 64; i++) used += (size_t)sprintf(text + used, "%s{\"attributes\":{\"POSITION\":0},\"material\":%d}", i ? "," : "", i);
    used += (size_t)sprintf(text + used, "]}],\"materials\":[");
    for (i = 0; i < 64; i++) used += (size_t)sprintf(text + used, "%s{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":%d}}}", i ? "," : "", i);
    used += (size_t)sprintf(text + used, "],\"textures\":[");
    for (i = 0; i < 64; i++) used += (size_t)sprintf(text + used, "%s{\"source\":%d}", i ? "," : "", i);
    used += (size_t)sprintf(text + used, "],\"images\":[");
    for (i = 0; i < 64; i++) used += (size_t)sprintf(text + used, "%s{\"bufferView\":1}", i ? "," : "");
    used += (size_t)sprintf(text + used, "],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
                                         "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":%d}],\"buffers\":[{}]}", (int)size + 12 + LONG);
    memset(text + used, ' ', 65536 - used);
    put(own, 0x46546C67u);
    put(own + 4, 2);
    put(own + 8, 20 + 65536 + 8 + LONG + 4096);
    put(own + 12, 65536);
    put(own + 16, 0x4E4F534Au);
    put(own + 20 + 65536, LONG + 4096);
    put(own + 20 + 65536 + 4, 0x004E4942u);
    began = clock();
    s = Glb_Read(own, 20 + 65536 + 8 + LONG + 4096, why, sizeof(why));
    if (s || !strstr(why, "too long to read")) printf("64 images: %s\n", s ? "taken" : why), failures++;
    CHECK(clock() - began < IN_TIME);
    Glb_Free(s);
    free(own);
}

/* Files of a few megabytes that are within every limit but one of time: each had held the game for minutes. */
static void in_time(void)
{
    char *many = malloc(1 << 22), *at;
    clock_t began;
    int which, i;
    for (which = 0; which < 4; which++) {
        const int nodes = which == 1 ? 30000 : 16000;
        at = many;
        at += sprintf(at, "{\"asset\":{\"version\":\"2.0\"},\"scenes\":[{\"nodes\":[0");
        for (i = 1; i < nodes; i++) at += sprintf(at, ",%d", i);
        at += sprintf(at, "]}],\"nodes\":[{\"mesh\":0}");
        for (i = 1; i < nodes; i++) at += sprintf(at, ",{\"mesh\":0}");
        if (which == 1) { /* a mesh of lines, which are left out, shown over and over */
            at += sprintf(at, "],\"meshes\":[{\"primitives\":[{\"mode\":1}");
            for (i = 1; i < nodes; i++) at += sprintf(at, ",{\"mode\":1}");
            at += sprintf(at, "]}],\"accessors\":[{");
        } else { /* an accessor with 200,000 members before those that are asked for, or whose count has a million digits, or as many in its exponent */
            at += sprintf(at, "],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],\"accessors\":[{");
            for (i = 0; i < 200000 && !which; i++) at += sprintf(at, "\"k%d\":0,", i);
            if (which) {
                at += sprintf(at, which == 2 ? "\"count\":3." : "\"count\":3e");
                memset(at, '0', 1000000);
                at += 1000000;
                *at++ = ',';
            }
        }
        sprintf(at, "\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"buffers\":[{\"byteLength\":36}]}");
        strcpy(json, many);
        began = clock();
        refused(which == 1 ? "more than 16384 objects" : which == 2 ? "no known kind" : "too long to read");
        CHECK(clock() - began < IN_TIME); /* some hundredths of one, and more with the sanitizers */
    }
    free(many);
    many_images();
}

/* --- what moves ------------------------------------------------------------ */

/* An arm along x of two bones, each corner held by one or by both, a flat thing with no bones that hangs on the second, and one that
 * nothing moves. Its clip turns the second bone a quarter round z in a second, from 0.5 on, and moves the first in one step. */
static const char *const arm =
    "{\"asset\":{\"version\":\"2.0\"},\"scenes\":[{\"nodes\":[0,1,4]}],"
    "\"nodes\":[{\"mesh\":0,\"skin\":0},{\"name\":\"upper\",\"children\":[2]},{\"name\":\"lower\",\"translation\":[1,0,0],\"children\":[3]},"
    "{\"mesh\":1,\"translation\":[0.5,0,0]},{\"mesh\":1,\"translation\":[0,3,0]}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]},{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
    "\"skins\":[{\"name\":\"arm\",\"joints\":[1,2],\"inverseBindMatrices\":3}],"
    "\"animations\":[{\"name\":\"Still\",\"channels\":[],\"samplers\":[]},{\"name\":\"Arm|Wave\",\"channels\":[{\"sampler\":1,\"target\":{\"node\":2,\"path\":\"rotation\"}},"
    "{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}},{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"weights\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":6,\"interpolation\":\"STEP\"},{\"input\":4,\"output\":5}]}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},{\"bufferView\":0,\"byteOffset\":36,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
    "{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},{\"bufferView\":0,\"byteOffset\":96,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},"
    "{\"bufferView\":0,\"byteOffset\":224,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},{\"bufferView\":0,\"byteOffset\":232,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"},"
    "{\"bufferView\":0,\"byteOffset\":264,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},{\"bufferView\":0,\"byteOffset\":288,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":360}],\"buffers\":[{\"byteLength\":360}]}";

static void make_arm(void)
{
    static const float places[9] = {0, 0, 0, 1, 0.5f, 0, 2, 0, 0}, shares[12] = {1, 0, 0, 0, 0.5f, 0.5f, 0, 0, 0, 2, 0, 0}, times[2] = {0.5f, 1.5f};
    static const uint8_t joints[12] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0};
    static const float binds[32] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -1, 0, 0, 1};
    static const float turns[8] = {0, 0, 0, 1, 0, 0, 0.70710678f, 0.70710678f}, moves[6] = {0, 0, 0, 0, 0, 4};
    static const float curve[18] = {9, 9, 9, 0, 0, 0, 0, 2, 0, 0, -2, 0, 1, 0, 0, 9, 9, 9}; /* in, itself, out, twice */
    memcpy(data, places, 36);
    memcpy(data + 36, joints, 12);
    memcpy(data + 48, shares, 48);
    memcpy(data + 96, binds, 128);
    memcpy(data + 224, times, 8);
    memcpy(data + 232, turns, 32);
    memcpy(data + 264, moves, 24);
    memcpy(data + 288, curve, 72);
    data_size = 360;
}

static size_t looked_size;
static int look(void *of, size_t at, uint8_t *out, size_t size)
{
    if (at > looked_size || size > looked_size - at) return 0;
    memcpy(out, (const uint8_t *)of + at, size);
    return 1;
}

static GlbScene *arm_of(size_t size)
{
    uint8_t *own = malloc(size ? size : 1);
    GlbScene *scene;
    memcpy(own, file, size);
    scene = Glb_ReadMoving(own, size, why, sizeof(why));
    if (size > 20) { /* and its count, from the head alone */
        const size_t head = Glb_Head(own, size);
        char other[400] = "";
        uint8_t *front = malloc(head ? head : 1);
        int count = 0;
        size_t memory = 0;
        memcpy(front, own, head);
        looked_size = size;
        if (head) count = Glb_Count(front, head, size, look, own, &memory, other, sizeof(other));
        /* What it will take is known before it is read, but for its clips. */
        if (scene && (memory > scene->bytes || scene->bytes - memory > sizeof(GlbMotion) + GLB_BONES_MOST * sizeof(GlbBone) +
                                                            scene->motion->number_count * 4 + (size_t)scene->motion->node_count * sizeof(GlbNode) + (size_t)scene->motion->track_count * sizeof(GlbTrack)))
            printf("%u bytes told of %u\n", (unsigned)memory, (unsigned)scene->bytes), failures++;
        if (scene && count != scene->index_count / 3) printf("%d triangles counted of %d\n", count, scene->index_count / 3), failures++;
        free(front);
    }
    free(own);
    return scene;
}

/* Where corner `i` is with the nodes as they are. */
static int corner_is(const GlbScene *s, const GlbTurn *nodes, int i, float x, float y, float z)
{
    float bones[GLB_BONES_MOST][3][4], at[3] = {0, 0, 0};
    const float *own = s->places[i];
    int k, n;
    if (!Glb_Bones(s, nodes, bones)) return 0;
    for (k = 0; k < 3; k++)
        for (n = 0; n < 4; n++) {
            const float *row = bones[s->holds[i].bone[n]][k];
            at[k] += (row[0] * own[0] + row[1] * own[1] + row[2] * own[2] + row[3]) * (float)s->holds[i].share[n] / 255;
        }
    if (fabsf(at[0] - x * GLB_UNITS) < 0.5f && fabsf(at[1] + y * GLB_UNITS) < 0.5f && fabsf(at[2] + z * GLB_UNITS) < 0.5f) return 1;
    printf("corner %d is at %.2f %.2f %.2f\n", i, at[0] / GLB_UNITS, -at[1] / GLB_UNITS, -at[2] / GLB_UNITS);
    return 0;
}

static int arm_sound(const GlbScene *s)
{
    const GlbMotion *m = s->motion;
    GlbTurn nodes[16];
    float bones[GLB_BONES_MOST][3][4];
    int i, k;
    if (!sound(s) || !m || m->bone_count < 1 || m->bone_count > GLB_BONES_MOST || m->node_count > 16) return 0;
    for (i = 0; i < s->vertex_count; i++) {
        int sum = 0;
        for (k = 0; k < 4; k++) {
            sum += s->holds[i].share[k];
            if (s->holds[i].bone[k] >= m->bone_count) return 0;
        }
        if (sum != 255) return 0;
    }
    for (i = 0; i < m->node_count; i++) if (m->nodes[i].parent >= i) return 0;
    for (i = -1; i < m->clip_count; i++)
        for (k = -1; k < 5; k++) {
            Glb_Pose(s, i, (float)k * 0.4f, nodes);
            if (!Glb_Bones(s, nodes, bones)) return 0;
        }
    return 1;
}

static void arm_wrong(const char *says, const char *from, const char *to)
{
    GlbScene *s;
    strcpy(json, arm);
    change(from, to);
    s = arm_of(pack(json));
    if (s || !strstr(why, says)) printf("wanted \"%s\", got %s\n", says, s ? "a scene" : why), failures++;
    Glb_Free(s);
}

static void moving(void)
{
    GlbTurn nodes[16], other[16];
    GlbScene *s;
    int i;
    make_arm();
    strcpy(json, arm);
    if (!(s = arm_of(pack(json)))) {
        printf("the arm: %s\n", why);
        failures++;
        return;
    }
    CHECK(arm_sound(s) && s->index_count == 9 && s->motion->node_count == 5 && s->motion->bone_count == 4 && s->motion->clip_count == 1);
    {   /* names as a manifest's are read: UTF-8, however the file has them; and cut between two characters */
        static const char *const names[][2] = {
            {"Repouso \\u00e9", "Repouso \xC3\xA9"}, {"Repouso \xC3\xA9", "Repouso \xC3\xA9"}, {"\\u4f11\\u307f", "\xE4\xBC\x91\xE3\x81\xBF"},
            {"\\ud83d\\udc09!", "\xF0\x9F\x90\x89!"}, {"a\\\"b\\/c", "a\"b/c"}, {"\\u0041|x", "A|x"}, {"\\u00", "u00"}, {"\\ud83d", "\xED\xA0\xBD"},
            {"0123456789012345678901234567890123456789012345678901234567890\xC3\xA9\xC3\xA9", "0123456789012345678901234567890123456789012345678901234567890\xC3\xA9"},
            {"01234567890123456789012345678901234567890123456789012345678901\xC3\xA9", "01234567890123456789012345678901234567890123456789012345678901"}};
        for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
            GlbScene *one;
            strcpy(json, arm);
            change("Arm|Wave", names[i][0]);
            one = arm_of(pack(json));
            if (!one || strcmp(one->motion->clips[0].name, names[i][1])) printf("the clip %s is called %s\n", names[i][0], one ? one->motion->clips[0].name : why), failures++;
            Glb_Free(one);
        }
        /* And one with an image, whose size its first bytes tell. */
        make_data();
        fresh();
        Glb_Free(arm_of(pack(json)));
        CHECK(!why[0]);
        make_arm();
        strcpy(json, arm);
        pack(json);
    }
    CHECK(!strcmp(s->motion->clips[0].name, "Arm|Wave") && close_to(s->motion->clips[0].from, 0.5f) && close_to(s->motion->clips[0].length, 1));
    CHECK(strstr(s->left_out, "clips that move no node") && !strstr(s->left_out, "skeleton") && !strstr(s->left_out, "animations"));
    CHECK(close_to(s->low[1], -350) && close_to(s->high[1], 0) && close_to(s->high[0], 350));
    CHECK(s->holds[1].share[0] + s->holds[1].share[1] == 255 && s->holds[2].share[1] == 255);
    Glb_Pose(s, -1, 0, nodes);
    CHECK(corner_is(s, nodes, 0, 0, 0, 0) && corner_is(s, nodes, 1, 1, 0.5f, 0) && corner_is(s, nodes, 2, 2, 0, 0));
    CHECK(corner_is(s, nodes, 6, 1.5f, 0, 0) && corner_is(s, nodes, 3, 0, 3, 0));
    Glb_Pose(s, 0, 9, nodes); /* no further than its end */
    CHECK(corner_is(s, nodes, 0, 0, 0, 4) && corner_is(s, nodes, 2, 1, 1, 4) && corner_is(s, nodes, 6, 1, 0.5f, 4) && corner_is(s, nodes, 8, 1, 2.5f, 4));
    CHECK(corner_is(s, nodes, 1, 0.75f, 0.25f, 4) && corner_is(s, nodes, 4, 1, 3.5f, 0)); /* half of it with each bone; what nothing moves */
    Glb_Pose(s, 0, 0.5f, nodes);
    CHECK(corner_is(s, nodes, 2, 1.70711f, 0.70711f, 0)); /* half a turn on, and the step not made yet */
    Glb_Pose(s, 0, 0, other);
    Glb_Between(s, other, nodes, 0.5f);
    CHECK(corner_is(s, nodes, 2, 1.92388f, 0.38268f, 0));
    /* A turn and what is the same turn with every sign the other way: no detour. */
    for (i = 0; i < 4; i++) s->motion->numbers[s->motion->tracks[0].values + 4 + (size_t)i] *= -1;
    Glb_Pose(s, 0, 0.5f, nodes);
    CHECK(s->motion->tracks[0].what == GLB_TURN && corner_is(s, nodes, 2, 1.70711f, 0.70711f, 0));
    for (i = 0; i < 5; i++) nodes[i] = s->motion->nodes[i].rest;
    CHECK(corner_is(s, nodes, 8, 3.5f, 0, 0));
    Glb_Free(s);

    strcpy(json, arm);
    change("\"output\":6,\"interpolation\":\"STEP\"", "\"output\":7,\"interpolation\":\"CUBICSPLINE\"");
    if ((s = arm_of(pack(json))) != NULL) {
        Glb_Pose(s, 0, 0.5f, nodes);
        CHECK(arm_sound(s) && close_to(nodes[1].move[0], 0.5f) && close_to(nodes[1].move[1], 0.5f)); /* 2 up as it goes, and 2 down as it comes */
        Glb_Pose(s, 0, 1, nodes);
        CHECK(close_to(nodes[1].move[0], 1) && close_to(nodes[1].move[1], 0));
        Glb_Free(s);
    } else printf("a curve: %s\n", why), failures++;

    arm_wrong("bone that its skeleton does not have", "\"joints\":[1,2]", "\"joints\":[1]");
    arm_wrong("do not go with its bones", "\"joints\":[1,2]", "\"joints\":[1,2,3]");
    arm_wrong("no bones", "\"joints\":[1,2]", "\"joints\":[]");
    arm_wrong("a bone that is not in the scene", "\"nodes\":[0,1,4]", "\"nodes\":[0,4]");
    arm_wrong("a skeleton that the file does not", "\"skin\":0", "\"skin\":1");
    arm_wrong("do not go with their times", "\"input\":4,\"output\":5", "\"input\":4,\"output\":6");
    arm_wrong("a sampler that it does not have", "\"sampler\":1", "\"sampler\":2");
    arm_wrong("in a way that is not known", "STEP", "HOP");
    arm_wrong("reads past its data", "\"byteOffset\":96", "\"byteOffset\":296");
    memcpy(data + 228, data + 36, 4); /* 0 comes after 0.5 */
    arm_wrong("not in order", "\"name\":\"arm\"", "\"name\":\"arm\"");
    make_arm();
    /* A node that mirrors: its triangles go round the other way, and its normals still look out. */
    strcpy(json, arm);
    change("{\"mesh\":1,\"translation\":[0,3,0]}", "{\"mesh\":1,\"scale\":[-1,1,1]}");
    if ((s = arm_of(pack(json))) != NULL) {
        CHECK(s->indices[4] == 5 && s->indices[5] == 4 && arm_sound(s));
        Glb_Free(s);
    } else printf("a mirror: %s\n", why), failures++;
}

static uint32_t state = 1;
static uint32_t any(uint32_t below)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state % below;
}

/* Bytes and numbers changed at random: how many were still scenes. */
static int shaken(long rounds, int arms)
{
    static const char *const numbers[] = {"0", "1", "2", "3", "5", "-1", "4294967295", "2147483647", "65535", "1e30", "-1e30", "1e-40", "0.5", "48", "49", "64", "5121",
                                          "5123", "5125", "5126", "null", "[]", "{}", "\"x\"", "true"};
    long round;
    int kept = 0;
    for (round = 0; round < rounds; round++) {
        size_t size;
        GlbScene *s;
        int k, changes = 1 + (int)any(4);
        if (arms) strcpy(json, arm);
        else fresh();
        for (k = 0; k < changes; k++) { /* a number of the JSON's for another, or a member's name lost */
            const size_t length = strlen(json);
            size_t at = any((uint32_t)length), end;
            static char rest[8192];
            while (at < length && !((json[at] >= '0' && json[at] <= '9') && strchr(":[,", json[at - 1]))) at++;
            if (at >= length || length > 6000) continue;
            for (end = at; strchr("0123456789.e-", json[end]); end++) continue;
            strcpy(rest, json + end);
            strcpy(json + at, numbers[any(sizeof(numbers) / sizeof(numbers[0]))]);
            strcat(json, rest);
        }
        size = pack(json);
        for (k = (int)any(4); k > 0; k--) file[any((uint32_t)size)] = (uint8_t)any(256);
        if (!any(8)) size = any((uint32_t)size);
        s = arms ? arm_of(size) : read_of(size);
        if (s && !(arms ? arm_sound(s) : sound(s))) {
            printf("round %ld: a scene that is not sound\n", round);
            failures++;
        }
        if (!s && !why[0]) {
            printf("round %ld: refused and no reason\n", round);
            failures++;
        }
        kept += s != NULL;
        Glb_Free(s);
    }
    return kept;
}

int main(int count, char **arguments)
{
    const long rounds = count > 1 ? atol(arguments[1]) : 20000;
    int kept;
    if (count > 2) state = (uint32_t)atol(arguments[2]) | 1;
    make_data();
    taken();
    broken();
    at_the_edges();
    in_time();
    kept = shaken(rounds, 0);
    CHECK(kept > rounds / 100 && kept < rounds); /* it tries both sides */
    printf("glb: %d failures; %ld changed files, %d still scenes\n", failures, rounds, kept);
    moving();
    kept = shaken(rounds, 1);
    CHECK(kept > rounds / 100 && kept < rounds);
    printf("glb, with bones and clips: %d failures; %ld changed files, %d still scenes\n", failures, rounds, kept);
    return failures != 0;
}
