/*
 * AmiWave - internet radio directory (radio-browser.info)
 */
#ifndef AW_RADIO_H
#define AW_RADIO_H

#include <exec/types.h>
#include <exec/tasks.h>

#define RADIO_MAX 120
#define RADIO_URL 240

struct Station {
    char name[72];
    char url[RADIO_URL];
    char info[48];               /* "US  128k  pop" */
};

struct RadioResult {
    int  n;
    char error[80];              /* "" when the search worked */
    struct Station st[RADIO_MAX];
};

enum { RADIO_TOP, RADIO_TAG, RADIO_NAME };

/* Starts a search in the background; gui_mask is signalled to gui when
   res is filled. FALSE if one is already running or it couldn't start. */
BOOL radio_search(int kind, const char *what, struct RadioResult *res, struct Task *gui, ULONG gui_mask);
BOOL radio_busy(void);
BOOL radio_take(void);    /* TRUE once when a search has finished */
void radio_stop(void);           /* stops a running search and waits */

/* set when https:// stations can be played (AmiSSL is installed) */
extern int radio_https_ok;

/* the JSON reader (also used by the host test) */
int radio_parse(struct RadioResult *r, const char *body);

#endif
