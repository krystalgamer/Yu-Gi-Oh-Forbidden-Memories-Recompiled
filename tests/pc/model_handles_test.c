/* src/pc/models/model_handles.c: a pool's entries belong to who took them. */
#include "pc/models/model_handles.h"
#include <stdio.h>

static int failures;
#define EXPECT(condition)                                                       \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "model_handles_test:%d: %s\n", __LINE__, #condition); \
            failures++;                                                         \
        }                                                                       \
    } while (0)

int main(void)
{
    ModelHandles pool = {10, 5, 3, {0}};
    int i;

    /* The first free one, an owner's most, the pool's most. */
    EXPECT(ModelHandles_Take(&pool, 0, 0) == 10 && ModelHandles_Take(&pool, 0, 0) == 11);
    EXPECT(ModelHandles_Take(&pool, 7, 0) == 12);
    EXPECT(ModelHandles_Take(&pool, 0, 0) == 13);
    EXPECT(ModelHandles_Take(&pool, 0, 0) == 0);
    EXPECT(ModelHandles_Held(&pool, 0) == 3 && ModelHandles_Held(&pool, 7) == 1 && ModelHandles_Held(&pool, 1) == 0);
    EXPECT(ModelHandles_Take(&pool, 7, 0) == 14 && ModelHandles_Take(&pool, 7, 0) == 0);

    /* Only its owner has an entry, and only by a handle of the pool. */
    EXPECT(ModelHandles_Entry(&pool, 0, 10) == 0 && ModelHandles_Entry(&pool, 7, 12) == 2);
    EXPECT(ModelHandles_Entry(&pool, 7, 10) == -1 && ModelHandles_Entry(&pool, 1, 12) == -1);
    EXPECT(ModelHandles_Entry(&pool, 0, 9) == -1 && ModelHandles_Entry(&pool, 7, 15) == -1);
    EXPECT(ModelHandles_Entry(&pool, 0, 0) == -1 && ModelHandles_Entry(&pool, 0, -2147483647 - 1) == -1 &&
           ModelHandles_Entry(&pool, 0, 2147483647) == -1);
    EXPECT(ModelHandles_Release(&pool, 7, 11) == -1 && ModelHandles_Entry(&pool, 0, 11) == 1);

    /* Given back: nobody's, once, and the next to be taken. */
    EXPECT(ModelHandles_Release(&pool, 0, 11) == 1 && ModelHandles_Release(&pool, 0, 11) == -1);
    EXPECT(ModelHandles_Entry(&pool, 0, 11) == -1);
    EXPECT(ModelHandles_Take(&pool, 7, 0) == 11 && ModelHandles_Entry(&pool, 0, 11) == -1);

    /* The handle asked for, or none. */
    EXPECT(ModelHandles_Release(&pool, 0, 13) == 3 && ModelHandles_Release(&pool, 0, 10) == 0);
    EXPECT(ModelHandles_Take(&pool, 0, 12) == 0 && ModelHandles_Take(&pool, 0, 99) == 0);
    EXPECT(ModelHandles_Take(&pool, 0, 13) == 13);

    /* Not an owner. A free entry is not owner -1's. */
    EXPECT(ModelHandles_Take(&pool, -1, 0) == 0 && ModelHandles_Entry(&pool, -1, 10) == -1);
    EXPECT(ModelHandles_Held(&pool, -1) == 0);

    /* Refused for good. */
    ModelHandles_Refuse(&pool, 0);
    ModelHandles_Refuse(&pool, 5);
    ModelHandles_Refuse(&pool, -1);
    EXPECT(ModelHandles_Take(&pool, 0, 0) == 0 && ModelHandles_Take(&pool, 0, 10) == 0);
    for (i = -3; i < 9; i++) {
        EXPECT(ModelHandles_Entry(&pool, i, 10) == -1);
    }
    if (failures) {
        return 1;
    }
    puts("model_handles_test: ok");
    return 0;
}
