/* The replay remote's timeline strip: its layout (replay_strip.h). */
#include "replay_strip.h"
#include <stdio.h>
#include <string.h>

/* `value` of `total` along `width` pixels from `left` (0 of 0 is the left). */
static int along(int left, int width, unsigned long long value, unsigned long long total)
{
    if (!total) return left;
    if (value > total) value = total;
    return left + (int)(value * (unsigned long long)width / total);
}

void ReplayStrip_Layout(const ReplayRemoteStrip *strip, ReplayStripLayout *layout)
{
    char elapsed[16], total[16];
    int width, heading;
    memset(layout, 0, sizeof(*layout));
    ReplayRemote_Clock(strip->elapsed, elapsed, sizeof(elapsed));
    ReplayRemote_Clock(strip->total, total, sizeof(total));
    snprintf(layout->text, sizeof(layout->text), "%s/%s", elapsed, total);
    layout->text_right = REPLAY_STRIP_INSIDE_RIGHT - REPLAY_STRIP_MARGIN;
    layout->text_middle = REPLAY_STRIP_INSIDE_TOP + REPLAY_STRIP_INSIDE_H / 2;
    layout->bar_left = REPLAY_STRIP_INSIDE_LEFT + REPLAY_STRIP_MARGIN;
    layout->bar_right = layout->text_right - (int)strlen(layout->text) * REPLAY_STRIP_LETTER - REPLAY_STRIP_GAP;
    if (layout->bar_right < layout->bar_left) layout->bar_right = layout->bar_left;
    layout->bar_top = layout->text_middle - REPLAY_STRIP_BAR_H / 2;
    layout->bar_bottom = layout->bar_top + REPLAY_STRIP_BAR_H;
    width = layout->bar_right - layout->bar_left;
    layout->played = along(layout->bar_left, width, strip->elapsed, strip->total);
    layout->dim_left = layout->dim_right = layout->played;
    if (strip->heading >= 0) {
        heading = along(layout->bar_left, width, (unsigned long long)strip->heading, strip->total);
        if (heading > layout->played) {
            layout->dim_right = heading;              /* ahead: dimmer from here to there */
        } else {
            layout->dim_left = heading;               /* behind: the bright part stops there, dimmer up to here */
            layout->played = heading;
        }
    }
}

unsigned ReplayStrip_Hash(const ReplayStripLayout *layout)
{
    unsigned hash = 2166136261u;
    const char *c;
    for (c = layout->text; *c; c++) hash = (hash ^ (unsigned char)*c) * 16777619u;
    hash = (hash ^ (unsigned)layout->played) * 16777619u;
    hash = (hash ^ (unsigned)layout->dim_left) * 16777619u;
    hash = (hash ^ (unsigned)layout->dim_right) * 16777619u;
    hash = (hash ^ (unsigned)layout->bar_right) * 16777619u;
    return hash ? hash : 1u;
}
