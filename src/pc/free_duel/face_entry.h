#ifndef MEMORIES_PC_FREE_DUEL_FACE_ENTRY_H
#define MEMORIES_PC_FREE_DUEL_FACE_ENTRY_H
#include "pc/mods/json.h"
#include <string.h>

/* Whether an entry gives a stock duelist a face and nothing else: it may then
 * come and go while the game runs (Duelists_PortraitsRefresh; mods.c
 * hash_without_live leaves the same entries out). */
static inline int Duelists_FaceEntry(const JsonValue *entry)
{
    const JsonValue *member;
    if (Json_TypeOf(entry) != JSON_OBJECT || !Json_String(Json_Member(entry, "replace"), NULL)) return 0;
    for (member = Json_At(entry, 0); member; member = Json_Next(member))
        if (strcmp(Json_Name(member), "replace") && strcmp(Json_Name(member), "portrait")) return 0;
    return 1;
}

#endif
