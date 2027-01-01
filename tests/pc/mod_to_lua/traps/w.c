//# fwrite_field
static struct { u8 n; s16 v; } r; static s32 t(s32 a, s32 b) { FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0; r.n = a; int k = (int)fwrite(&r.n, 1, 1, f); fclose(f); return k; }
//# fwrite_field_s16
static struct { u8 n; s16 v; } r; static s32 t(s32 a, s32 b) { FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0; r.v = a; int k = (int)fwrite(&r.v, sizeof r.v, 1, f); fclose(f); return k; }
//# fread_field
static struct { u8 n; s16 v; } r; static s32 t(s32 a, s32 b) { FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0; s32 x = a; fwrite(&x, sizeof x, 1, f); fclose(f); f = hh->open_data(hh, "notes.txt", "rb"); int k = (int)fread(&r.v, 2, 1, f); fclose(f); return k + r.v; }
//# fwrite_char
static s32 t(s32 a, s32 b) { FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0; char c = a; int k = (int)fwrite(&c, 1, 1, f); fclose(f); return k; }
//# v8_rest
struct R { char nick[6]; char tag[2]; u8 n; s16 v[2]; }; static struct R r[2];
static s32 t(s32 a, s32 b) { FILE *f = hh->open_data(hh, "notes.txt", "wb"); char in[80], c = a, line[20]; int n, i, h = 0, m; if (!f) return 0; m = snprintf(line, sizeof line, "%d", b); struct R *p = &r[a & 1]; snprintf(p->nick, sizeof p->nick, "%d", a & 999); p->tag[0] = 'x'; p->v[1] = a;
  h += (int)fwrite(p->nick, sizeof p->nick, 1, f); h += (int)fwrite(p->tag, 1, 2, f); fwrite(&c, 1, 1, f); fwrite(line + 1, 1, m - 1, f); fwrite("a\0b", 1, 4, f); fwrite(line, 1, strlen(line) + 1, f); fclose(f);
  f = hh->open_data(hh, "notes.txt", "rb"); n = (int)fread(in, 1, sizeof in, f); fclose(f); for (i = 0; i < n; i++) h = h * 31 + in[i]; return h + n; }
//# mem_field
static struct { u8 n; s16 v; s32 w[2]; s32 z; } r; static s32 t(s32 a, s32 b) { s32 y = a; r.z = b; r.v = a; memset(&r.v, 0, sizeof r.v); memcpy(&r.z, &y, sizeof y); memmove(&y, &r.w[1], 4); memset(&r.z, b & 1 ? 0xFF : 0, 4); memcpy(&r.w[1], &r.z, sizeof r.z); return r.v + r.z / 2 + y + r.w[1]; }
//# fields_of_a_save
struct Save { u8 n; s8 m; s16 v; u16 w; u32 big; s32 low; bool on; }; static struct Save r[3];
static s32 t(s32 a, s32 b)
{
    struct Save *p = &r[a & 1], in = {0}; s32 k = 0; FILE *f = hh->open_data(hh, "notes.txt", "wb");
    if (!f) return 0;
    p->n = (u8)a, p->m = (s8)b, p->v = (s16)a, p->w = (u16)b, p->big = (u32)a * 7u, p->low = -b, p->on = a > b; r[2] = *p;
    k += (s32)fwrite(&r[a & 1].n, 1, 1, f), k += (s32)fwrite(&p->m, sizeof p->m, 1, f), k += (s32)fwrite(&p->v, 1, sizeof p->v, f), k += (s32)fwrite(&p->w, 2, 1, f);
    k += (s32)fwrite(&(*p).big, sizeof(u32), 1, f), k += (s32)fwrite(&r[2].low, 4, 1, f), k += (s32)fwrite(&p->on, 1, 1, f);
    fclose(f);
    f = hh->open_data(hh, "notes.txt", "rb");
    if (!f) return 1;
    k += (s32)fread(&in.n, 1, 1, f), k += (s32)fread(&in.m, 1, 1, f), k += (s32)fread(&in.v, 2, 1, f), k += (s32)fread(&in.w, 1, 2, f), k += (s32)fread(&r[1].big, 4, 1, f);
    k += (s32)fread(&in.low, sizeof in.low, 1, f), k += (s32)fread(&in.on, 1, 1, f), k += (s32)fread(&in.n, 1, 1, f) * 1000;
    fclose(f);
    return k * 3 + in.n / 2 + in.m / 3 + in.v / 5 + in.w / 7 + (s32)(r[1].big / 9) + in.low / 11 + in.on * 50;
}
//# half_a_field
static struct { s16 v, w; s32 z; } r; static s32 t(s32 a, s32 b)
{
    u8 raw[8]; s32 i, n, h = 0; FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0;
    r.v = (s16)a, r.w = (s16)b, r.z = a ^ b; n = (s32)fwrite(&r.v, 1, 1, f), n += (s32)fwrite(&r.z, 1, 3, f), n += (s32)fwrite(&r.w, 2, 1, f); fclose(f);
    f = hh->open_data(hh, "notes.txt", "rb"); if (!f) return 1;
    for (i = 0; i < 8; i++) raw[i] = 9;
    n += (s32)fread(raw, 1, 8, f); fseek(f, 1, SEEK_SET); n += (s32)fread(&r.v, 1, 1, f), n += (s32)fread(&r.z, 4, 1, f), n += (s32)fread(&r.w, 2, 1, f) * 100; fclose(f);
    for (i = 0; i < 8; i++) h = h * 33 + raw[i];
    return h + n * 7 + r.v / 3 + r.w / 5 + r.z / 7;
}
//# on_into_the_next_field
static struct { s16 v, w; u8 k[4]; s32 z; } r, s; static s32 t(s32 a, s32 b)
{
    s32 n; FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0;
    r.v = (s16)a, r.w = (s16)b, r.k[1] = (u8)a, r.k[3] = (u8)b, r.z = a - b; n = (s32)fwrite(&r.v, 2, 2, f), n += (s32)fwrite(r.k, 1, 8, f), n += (s32)fwrite(&r.v, sizeof r, 1, f); fclose(f);
    f = hh->open_data(hh, "notes.txt", "rb"); if (!f) return 1;
    n += (s32)fread(&s.v, 1, sizeof s, f); fclose(f); return n + s.v / 3 + s.w / 5 + s.k[1] + s.k[3] * 3 + s.z / 7;
}
//# so_many_of_a_field
static struct { s16 v, w; s32 z; } r; static s32 t(s32 a, s32 b)
{
    s16 in[2] = {5, 6}; s32 n = 1 + (b & 1); FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0;
    r.v = (s16)a, r.w = (s16)b; n = (s32)fwrite(&r.v, sizeof r.v, n, f); fclose(f); f = hh->open_data(hh, "notes.txt", "rb"); if (!f) return 1;
    n += (s32)fread(in, 2, 2, f) * 10; fclose(f); return n + in[0] / 3 + in[1] / 5;
}
//# a_field_by_its_pointer
static int put(FILE *f, const s16 *v) { return (int)fwrite(v, sizeof *v, 1, f); } static int get(FILE *f, s16 *v) { return (int)fread(v, sizeof *v, 1, f); }
static struct { u8 n; s16 v[3], w; } r; static s32 t(s32 a, s32 b)
{
    s16 one = (s16)b; s32 n; FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0;
    r.w = (s16)a, r.v[1] = (s16)(a >> 3); n = put(f, &r.w) + put(f, &one) + put(f, &r.v[1]) + put(f, r.v); fclose(f);
    f = hh->open_data(hh, "notes.txt", "rb"); if (!f) return 1;
    n += get(f, &r.v[2]) + get(f, &r.w) + get(f, &one) + get(f, r.v) + get(f, &one) * 100; fclose(f); return n + r.w / 3 + one / 5 + r.v[2] / 7 + r.v[0];
}
//# the_games_fields
static s32 t(s32 a, s32 b)
{
    s32 n; FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0;
    n = (s32)fwrite(&gTest_aRecords[a & 3].a, 2, 1, f) + (s32)fwrite(&gTest_aRecords[1].d, 4, 1, f) + (s32)fwrite(gTest_aRecords[2].list, 2, 4, f); fclose(f);
    f = hh->open_data(hh, "notes.txt", "rb"); if (!f) return 1;
    n += (s32)fread(&gTest_aRecords[b & 3].at[1].x, 2, 1, f) + (s32)fread(&gTest_adwNumbers[a & 7], 4, 1, f) + (s32)fread(gTest_aRecords[3].list, 1, 8, f); fclose(f);
    return n + gTest_adwNumbers[a & 7] / 3 + gTest_aRecords[3].list[2];
}
//# a_whole_structure ! string.pack
static struct { s16 v, w; s32 z; } r; static s32 t(s32 a, s32 b) { FILE *f = hh->open_data(hh, "notes.txt", "wb"); if (!f) return 0; r.v = (s16)a; b = (s32)fwrite(&r, sizeof r, 1, f); fclose(f); return b; }
//# hook_gives_address
static void (*was)(TestRecord *, s32); static int seen; static void mine(TestRecord *r, s32 n) { if (!r) return; seen = r->b + r->list[n & 3]; r->c = (s8)(n / 3); r->at[n & 1].y -= 5; if (n & 4) was(r, n); }
#define INIT hh->hook(hh, (void *)BuildDeck_AddCard, (void *)mine, (void **)&was)
static s32 t(s32 a, s32 b) { BuildDeck_AddCard(&gTest_aRecords[a & 3], b); return seen; }
//# hook_only_fields
static int seen; static void mine(TestRecord *r, s32 n) { seen = r->d / 7 + r->low + n; r->middle = n; }
#define INIT hh->hook(hh, (void *)BuildDeck_AddCard, (void *)mine, NULL)
static s32 t(s32 a, s32 b) { BuildDeck_AddCard(&gTest_aRecords[a & 3], b); return seen; }
//# hook_follows_address
static void (*was)(TestRecord *, s32); static int depth(const TestRecord *r) { int n = 0; for (; r; r = r->next) n += r->b & 7; return n; } static int seen;
static void mine(TestRecord *r, s32 n) { TestRecord *on = r; if (r->next) on = r->next; seen = depth(on); u16 *list = on->list; list[n & 3] = (u16)(list[1] + 9); if (on == r) r->next = NULL; else r->next = on->next; was(on, n); }
#define INIT if (!hh->hook(hh, (void *)BuildDeck_AddCard, (void *)mine, (void **)&was)) return 0
static s32 t(s32 a, s32 b) { BuildDeck_AddCard(&gTest_aRecords[a & 3], b); return seen; }
//# hook_answers_address
static TestRecord *(*was)(s32); static TestRecord *mine(s32 i) { TestRecord *r = was(i); if (r->b & 1) r = was((i + 1) & 3); r->c++; return r; }
#define INIT hh->hook(hh, (void *)ModelEffect_GetCoefficient, (void *)mine, (void **)&was)
static s32 t(s32 a, s32 b) { TestRecord *r = ModelEffect_GetCoefficient(a & 3); return r->c * 3 + r->list[b & 3]; }
//# hook_by_helper ! a function that is not named here
static void (*was)(TestRecord *, s32); static int seen; static void mine(TestRecord *r, s32 n) { seen = r->b; r->d ^= n; was(r, n); }
static int put(void *of, void *by, void **kept) { return hh->hook(hh, of, by, kept); }
#define INIT put((void *)BuildDeck_AddCard, (void *)mine, (void **)&was)
static s32 t(s32 a, s32 b) { BuildDeck_AddCard(&gTest_aRecords[a & 3], b); return seen; }
