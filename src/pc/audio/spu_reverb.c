#include "spu_reverb.h"
#include <string.h>

const uint32_t SpuReverb_Bases[SPU_REVERB_MODES] = {0xFFFE, 0xFB28, 0xFC18, 0xF6F8, 0xF204,
                                                    0xEA44, 0xE128, 0xCFF8, 0xCFF8, 0xF880};

/* Off, Room, Studio A (small), B (medium), C (large), Hall, Space, Echo,
 * Delay, Pipe (psx-spx's "Half Echo"). */
const SpuReverbPreset SpuReverb_Presets[SPU_REVERB_MODES] = {
    {0, {0}},
    {0, {0x007D, 0x005B, 0x6D80, 0x54B8, 0xBED0, 0x0000, 0x0000, 0xBA80, 0x5800, 0x5300, 0x04D6,
         0x0333, 0x03F0, 0x0227, 0x0374, 0x01EF, 0x0334, 0x01B5, 0x0000, 0x0000, 0x0000, 0x0000,
         0x0000, 0x0000, 0x0000, 0x0000, 0x01B4, 0x0136, 0x00B8, 0x005C, 0x8000, 0x8000}},
    {0, {0x0033, 0x0025, 0x70F0, 0x4FA8, 0xBCE0, 0x4410, 0xC0F0, 0x9C00, 0x5280, 0x4EC0, 0x03E4,
         0x031B, 0x03A4, 0x02AF, 0x0372, 0x0266, 0x031C, 0x025D, 0x025C, 0x018E, 0x022F, 0x0135,
         0x01D2, 0x00B7, 0x018F, 0x00B5, 0x00B4, 0x0080, 0x004C, 0x0026, 0x8000, 0x8000}},
    {0, {0x00B1, 0x007F, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xB4C0, 0x5280, 0x4EC0, 0x0904,
         0x076B, 0x0824, 0x065F, 0x07A2, 0x0616, 0x076C, 0x05ED, 0x05EC, 0x042E, 0x050F, 0x0305,
         0x0462, 0x02B7, 0x042F, 0x0265, 0x0264, 0x01B2, 0x0100, 0x0080, 0x8000, 0x8000}},
    {0, {0x00E3, 0x00A9, 0x6F60, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xA680, 0x5680, 0x52C0, 0x0DFB,
         0x0B58, 0x0D09, 0x0A3C, 0x0BD9, 0x0973, 0x0B59, 0x08DA, 0x08D9, 0x05E9, 0x07EC, 0x04B0,
         0x06EF, 0x03D2, 0x05EA, 0x031D, 0x031C, 0x0238, 0x0154, 0x00AA, 0x8000, 0x8000}},
    {0, {0x01A5, 0x0139, 0x6000, 0x5000, 0x4C00, 0xB800, 0xBC00, 0xC000, 0x6000, 0x5C00, 0x15BA,
         0x11BB, 0x14C2, 0x10BD, 0x11BC, 0x0DC1, 0x11C0, 0x0DC3, 0x0DC0, 0x09C1, 0x0BC4, 0x07C1,
         0x0A00, 0x06CD, 0x09C2, 0x05C1, 0x05C0, 0x041A, 0x0274, 0x013A, 0x8000, 0x8000}},
    {0, {0x033D, 0x0231, 0x7E00, 0x5000, 0xB400, 0xB000, 0x4C00, 0xB000, 0x6000, 0x5400, 0x1ED6,
         0x1A31, 0x1D14, 0x183B, 0x1BC2, 0x16B2, 0x1A32, 0x15EF, 0x15EE, 0x1055, 0x1334, 0x0F2D,
         0x11F6, 0x0C5D, 0x1056, 0x0AE1, 0x0AE0, 0x07A2, 0x0464, 0x0232, 0x8000, 0x8000}},
    {0, {0x0001, 0x0001, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x8100, 0x0000, 0x0000, 0x1FFF,
         0x0FFF, 0x1005, 0x0005, 0x0000, 0x0000, 0x1005, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000,
         0x0000, 0x0000, 0x0000, 0x0000, 0x1004, 0x1002, 0x0004, 0x0002, 0x8000, 0x8000}},
    {0, {0x0001, 0x0001, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1FFF,
         0x0FFF, 0x1005, 0x0005, 0x0000, 0x0000, 0x1005, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000,
         0x0000, 0x0000, 0x0000, 0x0000, 0x1004, 0x1002, 0x0004, 0x0002, 0x8000, 0x8000}},
    {0, {0x0017, 0x0013, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0x8500, 0x5F80, 0x54C0, 0x0371,
         0x02AF, 0x02E5, 0x01DF, 0x02B0, 0x01D7, 0x0358, 0x026A, 0x01D6, 0x011E, 0x012D, 0x00B1,
         0x011F, 0x0059, 0x01A0, 0x00E3, 0x0058, 0x0040, 0x0028, 0x0014, 0x8000, 0x8000}},
};

/* The registers, in psx-spx's names. */
enum {
    dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2,
    mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME, mLDIFF, mRDIFF,
    mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2, vLIN, vRIN
};

/* The addresses a step reads and writes, kept as word offsets from the
 * buffer address. A "-1" is psx-spx's [m-2]: the word before. */
enum {
    A_dLSAME, A_dRSAME, A_mLSAME, A_mRSAME, A_mLSAME_1, A_mRSAME_1,
    A_dLDIFF, A_dRDIFF, A_mLDIFF, A_mRDIFF, A_mLDIFF_1, A_mRDIFF_1,
    A_mLCOMB1, A_mRCOMB1, A_mLCOMB2, A_mRCOMB2, A_mLCOMB3, A_mRCOMB3, A_mLCOMB4, A_mRCOMB4,
    A_mLAPF1, A_mRAPF1, A_LAPF1_d, A_RAPF1_d, A_mLAPF2, A_mRAPF2, A_LAPF2_d, A_RAPF2_d
};
_Static_assert(A_RAPF2_d + 1 == SPU_REVERB_OFFSETS, "offset count");

/* The 39-tap FIR's even taps c[0], c[2] .. c[18]; the odd ones are 0 but
 * c[19] (4000h), and c[38 - i] = c[i]. */
static const int fir[10] = {-0x0001, 0x0002, -0x000A, 0x0023, -0x0067, 0x010A, -0x0268, 0x0534, -0x0B90, 0x2806};
#define FIR_CENTRE 0x4000

static inline int clamp16(int value) { return value < -32768 ? -32768 : value > 32767 ? 32767 : value; }
static inline int vol(const SpuReverb *reverb, int reg) { return (int16_t)reverb->regs[reg]; }

void SpuReverb_ModeRegisters(uint32_t word, uint16_t regs[32])
{
    unsigned mode = word & 0xff;
    int delay = (int)(word >> 8 & 0xff), feedback = (int)(word >> 16 & 0xff);
    if (mode >= SPU_REVERB_MODES) mode = 0;
    memcpy(regs, SpuReverb_Presets[mode].regs, sizeof(SpuReverb_Presets[mode].regs));
    /* SpuSetReverbModeParam's delay time and feedback (SpuSetReverbModeParam): at
     * their defaults (127, and 127 for Echo, 0 for Delay) they give the
     * table's own values. */
    if (mode == 7 || mode == 8) {
        int long_delay = (delay << 13) / 127, short_delay = (delay << 12) / 127;
        regs[mLSAME] = (uint16_t)(long_delay - regs[dAPF1]);
        regs[mRSAME] = (uint16_t)(short_delay - regs[dAPF2]);
        regs[dLSAME] = (uint16_t)(regs[dRSAME] + short_delay);
        regs[mLCOMB1] = (uint16_t)(regs[mRCOMB1] + short_delay);
        regs[mLAPF1] = (uint16_t)(regs[mLAPF2] + short_delay);
        regs[mRAPF1] = (uint16_t)(regs[mRAPF2] + short_delay);
        regs[vWALL] = (uint16_t)((feedback * 0x8100) / 127);
    }
}

static uint32_t offset(const SpuReverb *reverb, int64_t words)
{
    int64_t at = words % (int64_t)reverb->words;
    return (uint32_t)(at < 0 ? at + reverb->words : at);
}

static void addresses(SpuReverb *reverb)
{
    static const signed char plain[][2] = {
        {A_dLSAME, dLSAME}, {A_dRSAME, dRSAME}, {A_mLSAME, mLSAME}, {A_mRSAME, mRSAME},
        {A_dLDIFF, dLDIFF}, {A_dRDIFF, dRDIFF}, {A_mLDIFF, mLDIFF}, {A_mRDIFF, mRDIFF},
        {A_mLCOMB1, mLCOMB1}, {A_mRCOMB1, mRCOMB1}, {A_mLCOMB2, mLCOMB2}, {A_mRCOMB2, mRCOMB2},
        {A_mLCOMB3, mLCOMB3}, {A_mRCOMB3, mRCOMB3}, {A_mLCOMB4, mLCOMB4}, {A_mRCOMB4, mRCOMB4},
        {A_mLAPF1, mLAPF1}, {A_mRAPF1, mRAPF1}, {A_mLAPF2, mLAPF2}, {A_mRAPF2, mRAPF2}};
    const uint16_t *r = reverb->regs;
    unsigned i;
    for (i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) {
        reverb->offsets[(int)plain[i][0]] = offset(reverb, (int64_t)r[(int)plain[i][1]] * 4);
    }
    reverb->offsets[A_mLSAME_1] = offset(reverb, (int64_t)r[mLSAME] * 4 - 1);
    reverb->offsets[A_mRSAME_1] = offset(reverb, (int64_t)r[mRSAME] * 4 - 1);
    reverb->offsets[A_mLDIFF_1] = offset(reverb, (int64_t)r[mLDIFF] * 4 - 1);
    reverb->offsets[A_mRDIFF_1] = offset(reverb, (int64_t)r[mRDIFF] * 4 - 1);
    reverb->offsets[A_LAPF1_d] = offset(reverb, ((int64_t)r[mLAPF1] - r[dAPF1]) * 4);
    reverb->offsets[A_RAPF1_d] = offset(reverb, ((int64_t)r[mRAPF1] - r[dAPF1]) * 4);
    reverb->offsets[A_LAPF2_d] = offset(reverb, ((int64_t)r[mLAPF2] - r[dAPF2]) * 4);
    reverb->offsets[A_RAPF2_d] = offset(reverb, ((int64_t)r[mRAPF2] - r[dAPF2]) * 4);
}

void SpuReverb_Reset(SpuReverb *reverb)
{
    memset(reverb, 0, sizeof(*reverb));
    SpuReverb_SetBase(reverb, SPU_REVERB_OFF_BASE);
}

void SpuReverb_SetRegisters(SpuReverb *reverb, const uint16_t regs[32])
{
    memcpy(reverb->regs, regs, sizeof(reverb->regs));
    addresses(reverb);
}

void SpuReverb_SetBase(SpuReverb *reverb, uint32_t base)
{
    const uint32_t lowest = (0x80000u - SPU_REVERB_AREA_WORDS * 2u) / 8u;
    base &= 0xffff;
    if (base < lowest) base = lowest;
    reverb->base = base;
    reverb->words = (0x80000u - base * 8u) / 2u;
    reverb->current = 0;
    memset(reverb->area, 0, reverb->words * sizeof(reverb->area[0]));
    addresses(reverb);
}

void SpuReverb_Clear(SpuReverb *reverb)
{
    memset(reverb->area, 0, reverb->words * sizeof(reverb->area[0]));
    memset(reverb->in, 0, sizeof(reverb->in));
    memset(reverb->out, 0, sizeof(reverb->out));
}

void SpuReverb_Loaded(SpuReverb *reverb)
{
    if (reverb->words == 0 || reverb->words > SPU_REVERB_AREA_WORDS || reverb->current >= reverb->words) {
        SpuReverb_Reset(reverb); /* not a state this build wrote */
        return;
    }
    reverb->in_at &= 63;
    reverb->out_at &= 31;
    reverb->phase &= 1;
    addresses(reverb);
}

/* One 22.05 kHz step of psx-spx's formula. Its own function so a profile
 * shows it apart from the resampling (not on the arm64 translated builds,
 * whose guest pass drops a unit's noinline: there it is in SpuReverb_Frame). */
__attribute__((noinline)) static void reverb_step(SpuReverb *reverb, const int in[2], int out[2])
{
    int16_t *const area = reverb->area;
    const uint32_t words = reverb->words, current = reverb->current;
    const uint32_t *const off = reverb->offsets;
    const int iir = vol(reverb, vIIR), wall = vol(reverb, vWALL), apf1 = vol(reverb, vAPF1), apf2 = vol(reverb, vAPF2);
    const int lin = (vol(reverb, vLIN) * in[0]) >> 15, rin = (vol(reverb, vRIN) * in[1]) >> 15;
    int lout, rout, t;
#define AT(a) area[current + off[a] < words ? current + off[a] : current + off[a] - words]
    if (reverb->enabled) {
        /* Same side, then different side: (in + [d]*vWALL - [m-2])*vIIR + [m-2]. */
#define REFLECT(m, m_1, d, input)                                                                        \
        do {                                                                                              \
            const int previous = AT(m_1);                                                                 \
            const int64_t inner = (int64_t)(input + ((AT(d) * wall) >> 15) - previous);                  \
            AT(m) = (int16_t)clamp16((int)((inner * iir) >> 15) + previous);                              \
        } while (0)
        REFLECT(A_mLSAME, A_mLSAME_1, A_dLSAME, lin);
        REFLECT(A_mRSAME, A_mRSAME_1, A_dRSAME, rin);
        REFLECT(A_mLDIFF, A_mLDIFF_1, A_dRDIFF, lin);
        REFLECT(A_mRDIFF, A_mRDIFF_1, A_dLDIFF, rin);
#undef REFLECT
    }
    lout = clamp16(((vol(reverb, vCOMB1) * AT(A_mLCOMB1)) >> 15) + ((vol(reverb, vCOMB2) * AT(A_mLCOMB2)) >> 15) +
                   ((vol(reverb, vCOMB3) * AT(A_mLCOMB3)) >> 15) + ((vol(reverb, vCOMB4) * AT(A_mLCOMB4)) >> 15));
    rout = clamp16(((vol(reverb, vCOMB1) * AT(A_mRCOMB1)) >> 15) + ((vol(reverb, vCOMB2) * AT(A_mRCOMB2)) >> 15) +
                   ((vol(reverb, vCOMB3) * AT(A_mRCOMB3)) >> 15) + ((vol(reverb, vCOMB4) * AT(A_mRCOMB4)) >> 15));
    /* Out = Out - v*[m-d], [m] = Out, Out = Out*v + [m-d]: read again after
     * the write, which is the same word when d is 0. */
#define ALL_PASS(value, m, m_d, v)                                                 \
    do {                                                                           \
        t = AT(m_d);                                                               \
        value = clamp16(value - ((v * t) >> 15));                                  \
        if (reverb->enabled) AT(m) = (int16_t)value;                               \
        t = AT(m_d);                                                               \
        value = clamp16(((value * v) >> 15) + t);                                  \
    } while (0)
    ALL_PASS(lout, A_mLAPF1, A_LAPF1_d, apf1);
    ALL_PASS(rout, A_mRAPF1, A_RAPF1_d, apf1);
    ALL_PASS(lout, A_mLAPF2, A_LAPF2_d, apf2);
    ALL_PASS(rout, A_mRAPF2, A_RAPF2_d, apf2);
#undef ALL_PASS
#undef AT
    out[0] = clamp16((lout * reverb->depth[0]) >> 15);
    out[1] = clamp16((rout * reverb->depth[1]) >> 15);
    reverb->current = current + 1 == words ? 0 : current + 1;
}

void SpuReverb_Frame(SpuReverb *reverb, int send_left, int send_right, int wet[2])
{
    const uint32_t at = reverb->in_at = (reverb->in_at + 1) & 63;
    const uint32_t runs = reverb->phase; /* odd frames: 1, 3, 5 .. from the reset */
    int c, k;
    reverb->in[0][at] = reverb->in[0][at + 64] = (int16_t)clamp16(send_left);
    reverb->in[1][at] = reverb->in[1][at + 64] = (int16_t)clamp16(send_right);
    reverb->phase = runs ^ 1;
    if (runs) {
        int down[2], up[2];
        uint32_t to;
        for (c = 0; c < 2; c++) {
            const int16_t *x = &reverb->in[c][at + 64 - 38]; /* x[38] is this frame's */
            int sum = FIR_CENTRE * x[19];
            for (k = 0; k < 10; k++) sum += fir[k] * (x[2 * k] + x[38 - 2 * k]);
            down[c] = clamp16(sum >> 15);
        }
        reverb_step(reverb, down, up);
        to = reverb->out_at = (reverb->out_at + 1) & 31;
        for (c = 0; c < 2; c++) {
            const int16_t *y = &reverb->out[c][to + 32 - 19]; /* y[19] is this step's */
            int sum = 0;
            reverb->out[c][to] = reverb->out[c][to + 32] = (int16_t)up[c];
            /* zero-stuffed: on this frame the even taps meet the steps */
            for (k = 0; k < 10; k++) sum += fir[k] * (y[k] + y[19 - k]);
            wet[c] = clamp16(sum >> 14);
        }
    } else {
        /* the centre tap meets the step nine before the last; the even taps meet zeros */
        wet[0] = reverb->out[0][reverb->out_at + 32 - 9];
        wet[1] = reverb->out[1][reverb->out_at + 32 - 9];
    }
}
