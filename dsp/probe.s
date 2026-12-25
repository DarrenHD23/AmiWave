/* MemSpeed.dsp - the DSP3210 side of MemSpeed (tools/memspeed.c).
   Each time the 68k triggers DSP interrupt 1 it copies longs from one
   address to another, repeatedly, so the 68k can time how fast the DSP
   reads and writes each kind of memory and check that it can reach it.
   The program and its copy loop stay in host memory (Chip RAM), like the
   copy routines of AmiWave.dsp. */

#define AddressPR(LAB) pc + LAB - (.+8);

#define ST_BOOTED 0x00000001
#define ST_BUSY   0x00000002
#define ST_DONE   0x00000003
#define ST_DEAD   0x80000000

.align 4
.rsect "MEMPROBE",TEXT

.global probemain
probemain:
        r22 = AddressPR(Vec_tab)
        r4 = (ushort24)0x8000
        emr = (short)r4                 // enable DSP interrupt 1
        3*nop
        r4 = (long)ST_BOOTED
        r3 = status
        *r3 = r4
        nop
frame:
        waiti                           // the 68k wakes us with int 1
        nop
        r1 = data_input
        nop
        r5 = *r1++                      // seq
        r6 = *r1++                      // source
        r7 = *r1++                      // destination
        r8 = *r1++                      // longs per pass - 1
        r9 = *r1++                      // passes - 2
        r10 = *r1++                     // source step per pass (bytes)
        r11 = *r1++                     // destination step per pass
        nop
        nop
        r4 = (long)ST_BUSY
        r3 = status
        *r3 = r4
        nop
pass:
        r2 = r6
        r3 = r7
        nop
        do 0,r8
                a0 = (*r3++ = *r2++) * a0
        nop
        r6 = r6 + r10
        r7 = r7 + r11
        if(r9-- >= 0) pcgoto pass
        nop
        nop
        r3 = out_seq
        *r3 = r5
        r4 = (long)ST_DONE
        r3 = status
        *r3 = r4
        nop
        pcgoto frame
        nop

.global data_input
.global data_output
data_input:
in_seq:     long 0
in_src:     long 0
in_dst:     long 0
in_count:   long 0
in_passes:  long 0
in_sstep:   long 0
in_dstep:   long 0
data_output:
status:     long 0
out_seq:    long 0

Vec_tab:
        if(true) pcgoto trap_dead       // reset
        nop
        if(true) pcgoto trap_dead       // bus error
        nop
        if(true) pcgoto trap_dead       // illegal instruction
        nop
        if(true) pcgoto trap_dead       // reserved
        nop
        if(true) pcgoto trap_dead       // address error
        nop
        if(true) pcgoto trap_dead       // DAU over/underflow
        nop
        if(true) pcgoto trap_dead       // NaN
        nop
        if(true) pcgoto trap_dead       // reserved
        nop
        if(true) pcgoto trap_int        // int 0
        nop
        if(true) pcgoto trap_dead       // timer
        nop
        if(true) pcgoto trap_dead       // reserved
        nop
        if(true) pcgoto trap_dead       // boot rom
        nop
        if(true) pcgoto trap_dead       // reserved
        nop
        if(true) pcgoto trap_dead       // reserved
        nop
        if(true) pcgoto trap_dead       // reserved
        nop
        if(true) pcgoto trap_int        // int 1
        nop

trap_dead:
        r4 = (long)ST_DEAD
        r3 = status
        *r3 = r4
        nop
        waiti
        pcgoto .
        nop

trap_int:       // only wakes the base level from waiti
        3*nop
        ireturn
        nop
