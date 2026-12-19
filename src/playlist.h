/*
 * AmiWave - playlist (exec List, usable directly by a GadTools ListView)
 */
#ifndef AW_PLAYLIST_H
#define AW_PLAYLIST_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/nodes.h>

struct PlItem {
    struct Node node;      /* ln_Name points to name */
    char  name[96];
    char *location;        /* file path or http:// address */
};

struct Playlist {
    struct List list;
    LONG count;
};

void pl_init(struct Playlist *pl);
struct PlItem *pl_add(struct Playlist *pl, const char *location, const char *name);
void pl_remove(struct Playlist *pl, struct PlItem *it);
void pl_clear(struct Playlist *pl);
struct PlItem *pl_get(struct Playlist *pl, LONG index);
LONG pl_index(struct Playlist *pl, struct PlItem *it);
struct PlItem *pl_find(struct Playlist *pl, const char *location);

/* .m3u and .pls; returns number of items added, -1 on error */
LONG pl_load(struct Playlist *pl, const char *path);
BOOL pl_save(struct Playlist *pl, const char *path);

#endif
