/*
 * AmiWave - playlist handling, .m3u / .pls load and save
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <clib/alib_protos.h>

#include <string.h>

#include "playlist.h"
#include "shared.h"
#include "source.h"

void pl_init(struct Playlist *pl)
{
    NewList(&pl->list);
    pl->count = 0;
}

struct PlItem *pl_add(struct Playlist *pl, const char *location, const char *name)
{
    struct PlItem *it;
    LONG len = strlen(location);
    if (len == 0) return NULL;
    it = AllocVec(sizeof(struct PlItem) + len + 1, MEMF_ANY | MEMF_CLEAR);
    if (!it) return NULL;
    it->location = (char *)(it + 1);
    strcpy(it->location, location);
    if (name && name[0])
        aw_strlcpy(it->name, name, sizeof(it->name));
    else {
        char *dot;
        aw_strlcpy(it->name, src_display_name(location), sizeof(it->name));
        if (strncmp(location, "http", 4) != 0) {
            dot = strrchr(it->name, '.');
            if (dot && dot != it->name) *dot = 0;
        }
    }
    it->node.ln_Name = it->name;
    AddTail(&pl->list, &it->node);
    pl->count++;
    return it;
}

void pl_remove(struct Playlist *pl, struct PlItem *it)
{
    Remove(&it->node);
    FreeVec(it);
    pl->count--;
}

void pl_clear(struct Playlist *pl)
{
    struct Node *n;
    while ((n = RemHead(&pl->list)) != NULL) FreeVec(n);
    pl->count = 0;
}

struct PlItem *pl_get(struct Playlist *pl, LONG index)
{
    struct Node *n;
    if (index < 0) return NULL;
    for (n = pl->list.lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (index-- == 0) return (struct PlItem *)n;
    return NULL;
}

LONG pl_index(struct Playlist *pl, struct PlItem *it)
{
    struct Node *n;
    LONG i = 0;
    for (n = pl->list.lh_Head; n->ln_Succ; n = n->ln_Succ, i++)
        if ((struct PlItem *)n == it) return i;
    return -1;
}

struct PlItem *pl_find(struct Playlist *pl, const char *location)
{
    struct Node *n;
    for (n = pl->list.lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (!strcmp(((struct PlItem *)n)->location, location)) return (struct PlItem *)n;
    return NULL;
}

static void chomp(char *s)
{
    int l = strlen(s);
    while (l > 0 && (s[l - 1] == '\n' || s[l - 1] == '\r' || s[l - 1] == ' ' || s[l - 1] == '\t'))
        s[--l] = 0;
}

/* make a relative path in a playlist relative to the playlist's drawer */
static void resolve(char *out, LONG size, const char *base, const char *entry)
{
    if (strchr(entry, ':') || !base[0]) {
        aw_strlcpy(out, entry, size);
        return;
    }
    aw_strlcpy(out, base, size);
    AddPart((STRPTR)out, (STRPTR)entry, size);
}

LONG pl_load(struct Playlist *pl, const char *path)
{
    BPTR fh;
    char line[600], name[96], full[600], base[400];
    LONG added = 0;
    int is_pls = 0;
    char *pp;

    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (!fh) return -1;

    aw_strlcpy(base, path, sizeof(base));
    pp = (char *)PathPart((STRPTR)base);
    *pp = 0;

    name[0] = 0;
    while (FGets(fh, (STRPTR)line, sizeof(line) - 1)) {
        char *l = line;
        chomp(l);
        while (*l == ' ' || *l == '\t') l++;
        if (!*l) continue;
        if (!strcmp(l, "[playlist]")) { is_pls = 1; continue; }

        if (is_pls) {
            /* FileN=location / TitleN=name: titles come after the file */
            char *eq = strchr(l, '=');
            if (!eq) continue;
            if (!strncmp(l, "File", 4)) {
                resolve(full, sizeof(full), base, eq + 1);
                pl_add(pl, full, NULL);
                added++;
            } else if (!strncmp(l, "Title", 5) && pl->count > 0) {
                struct PlItem *last = (struct PlItem *)pl->list.lh_TailPred;
                aw_strlcpy(last->name, eq + 1, sizeof(last->name));
            }
            continue;
        }

        if (l[0] == '#') {
            if (!strncmp(l, "#EXTINF:", 8)) {
                char *comma = strchr(l, ',');
                if (comma) aw_strlcpy(name, comma + 1, sizeof(name));
            }
            continue;
        }
        resolve(full, sizeof(full), base, l);
        pl_add(pl, full, name);
        name[0] = 0;
        added++;
    }
    Close(fh);
    return added;
}

BOOL pl_save(struct Playlist *pl, const char *path)
{
    BPTR fh;
    struct Node *n;
    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (!fh) return FALSE;
    FPuts(fh, (STRPTR)"#EXTM3U\n");
    for (n = pl->list.lh_Head; n->ln_Succ; n = n->ln_Succ) {
        struct PlItem *it = (struct PlItem *)n;
        FPuts(fh, (STRPTR)"#EXTINF:-1,");
        FPuts(fh, (STRPTR)it->name);
        FPuts(fh, (STRPTR)"\n");
        FPuts(fh, (STRPTR)it->location);
        FPuts(fh, (STRPTR)"\n");
    }
    Close(fh);
    return TRUE;
}
