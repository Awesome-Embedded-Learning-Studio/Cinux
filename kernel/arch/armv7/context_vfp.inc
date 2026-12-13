@ Cooperative switch at a C++ call boundary (AAPCS32). The compiler already
@ spills caller-saved registers. CpuContext asserts the offsets used here.
.macro save_preserved_vfp ctx, tmp
    add     \tmp, \ctx, #72
    vstmia  \tmp, {d8-d15}
    vmrs    \tmp, fpscr
    str     \tmp, [\ctx, #136]
.endm

.macro load_preserved_vfp ctx, tmp
    add     \tmp, \ctx, #72
    vldmia  \tmp, {d8-d15}
    ldr     \tmp, [\ctx, #136]
    vmsr    fpscr, \tmp
.endm
