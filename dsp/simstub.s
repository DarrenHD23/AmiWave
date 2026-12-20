/* simulator only: jump from the reset address to the program */
.align 4
.rsect "SIMSTUB",TEXT
        r1 = vismain
        goto r1
        nop
