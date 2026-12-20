/*
 * AmiWave PowerPC module entry point.
 *
 * Called by WarpOS RunPPC() with the job pointer in r3. Moves to the
 * stack the 68k side allocated for us (job->stack_top), so the decoder
 * never depends on the size of the WarpOS mirror task's stack, then calls
 * aw_ppc_main(job) and returns its result in r3.
 */
        .section .text.entry,"ax",@progbits
        .align  2
        .globl  aw_ppc_entry
        .type   aw_ppc_entry,@function
aw_ppc_entry:
        mflr    0
        mr      12,1                /* caller's stack pointer           */
        lwz     11,0(3)             /* job->stack_top                   */
        rlwinm  11,11,0,0,27        /* align down to 16 bytes           */
        stwu    12,-32(11)          /* new frame, back chain to old sp  */
        mr      1,11
        stw     0,8(1)              /* our return address               */
        stw     12,12(1)            /* the old stack pointer            */
        bl      aw_ppc_main
        lwz     0,8(1)
        lwz     1,12(1)
        mtlr    0
        blr
        .size   aw_ppc_entry,.-aw_ppc_entry
        .section .note.GNU-stack,"",@progbits
