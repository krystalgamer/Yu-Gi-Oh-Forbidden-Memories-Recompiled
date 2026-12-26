/* A fixed pool's handles and their owners: model_handles.h. */
#include "model_handles.h"

int ModelHandles_Held(const ModelHandles *pool, int owner)
{
    int i, held = 0;
    for (i = 0; i < pool->count; i++) {
        held += owner >= 0 && pool->holder[i] == owner + 1;
    }
    return held;
}

int ModelHandles_Take(ModelHandles *pool, int owner, int wanted)
{
    int i;
    if (owner < 0 || owner >= 0x7FFF || ModelHandles_Held(pool, owner) >= pool->each) {
        return 0;
    }
    for (i = 0; i < pool->count; i++) {
        if (pool->holder[i] == 0 && (!wanted || wanted == pool->first + i)) {
            pool->holder[i] = (short)(owner + 1);
            return pool->first + i;
        }
    }
    return 0;
}

int ModelHandles_Entry(const ModelHandles *pool, int owner, int handle)
{
    if (owner < 0 || handle < pool->first || handle - pool->first >= pool->count ||
        pool->holder[handle - pool->first] != owner + 1) {
        return -1;
    }
    return handle - pool->first;
}

int ModelHandles_Release(ModelHandles *pool, int owner, int handle)
{
    int entry = ModelHandles_Entry(pool, owner, handle);
    if (entry >= 0) {
        pool->holder[entry] = 0;
    }
    return entry;
}

void ModelHandles_Refuse(ModelHandles *pool, int entry)
{
    if (entry >= 0 && entry < pool->count) {
        pool->holder[entry] = -1;
    }
}
