/*
 * AmiWave - the Z3660 card's registers (classic 68k builds): where they are,
 * its temperatures (tools/meter.c) and its interrupt (player.c).
 * Offsets as in the card's own drivers (shanshe/Z3660, common/z3660_regs.h).
 */
#ifndef AW_Z3660_H
#define AW_Z3660_H
#if defined(__mc68000__) && !defined(__AROS__) && !defined(__MORPHOS__)
#include <exec/execbase.h>
#include <libraries/configvars.h>
#include <proto/exec.h>
#include <string.h>

#define Z3660_MANU 0x144B
#define Z3660_PROD 1
#define Z3660_FIXED 0x10000000UL        /* where it is with its autoconfig off */
#define Z_CONFIG      0x104             /* 8 + bits: take back an interrupt */
#define Z_ETH_RX      0x194             /* write: done with this packet, the next one */
#define Z_ETH_RX_ADDR 0x1A4             /* where in the card's memory the packet waits */
#define Z_FW_VERSION  0x1A0             /* major in the bits from 8 up: 1 */
#define Z_INT_STATUS  0x1A8             /* interrupts waiting: 1 network, 2 sound, 4 USB */
#define Z_TEMPERATURE 0x1D4             /* tenths of a degree C */
#define Z_060_TEMP    0x22C             /* hundredths: the 68060's own thermal resistor, as calibrated in
                                           the card's settings; 0 or 200 C: no sensible reading */

static struct ConfigDev *z3660_config_dev(struct Library *base, struct ConfigDev *old, LONG manu, LONG prod)
{
    register struct ConfigDev *d0 __asm("d0") = (struct ConfigDev *)manu;
    register LONG d1 __asm("d1") = prod;
    register struct ConfigDev *a0 __asm("a0") = old;
    register struct Library *a6 __asm("a6") = base;
    __asm volatile ("jsr a6@(-72:W)" : "+r"(d0), "+r"(d1), "+r"(a0) : "r"(a6) : "a1", "cc", "memory");
    return d0;
}

/* is some Z3660 driver loaded? */
static int z3660_software(struct List *l)
{
    struct Node *n;
    for (n = l->lh_Head; n->ln_Succ; n = n->ln_Succ)
        if (n->ln_Name && (n->ln_Name[0] | 0x20) == 'z' && !strncmp(n->ln_Name + 1, "3660", 4)) return 1;
    return 0;
}

/* the card's registers, from the list of expansion boards; NULL: no card.
   With its autoconfig switched off it isn't in the list; it is at a fixed
   address then, but that is only looked at when a Z3660 driver is loaded: on
   another Amiga there may be nothing at all at that address, or something
   else */
static volatile UBYTE *z3660_find(void)
{
    struct Library *exp = OpenLibrary((STRPTR)"expansion.library", 0);
    struct ConfigDev *cd = NULL;
    volatile UBYTE *r = NULL;
    if (exp) {
        cd = z3660_config_dev(exp, NULL, Z3660_MANU, Z3660_PROD);
        CloseLibrary(exp);
    }
    if (cd) r = (volatile UBYTE *)cd->cd_BoardAddr;
    else {
        int there;
        Forbid();
        there = z3660_software(&SysBase->DeviceList) || z3660_software(&SysBase->LibList) ||
                z3660_software(&SysBase->ResourceList);
        Permit();
        if (there) r = (volatile UBYTE *)Z3660_FIXED;
    }
    if (r && *(volatile ULONG *)(r + Z_FW_VERSION) >> 8 != 1) r = NULL;     /* as ZTop checks it */
    return r;
}
#endif
#endif
