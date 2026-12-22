    .section .text
    .globl _start

// Readout image: one store pair per core.
//
// One CTA per core (GRID_X = NUM_CORES, BLOCK_X = all threads of a core), so
// each core runs exactly one CTA. Lane 0 of each core publishes two words at a
// 64 B stride keyed on %coreid, which is the only id that is unique per core:
// %ctaid is the dispatcher slot and every core's first CTA reports 0.
//
// The value carries the core id in its low bits, so a missing core, a core that
// stored twice and two cores aliased onto one address are three different
// comparisons rather than one plausible word. The 64 B stride puts each core on
// its own line: with a shared line a lost store could hide behind another
// core's byte enables, and an off-by-one core id lands on the guard word one
// stride past the map instead of on core 0.

    .set RESULT_BASE, 0x80002000
    .set CORE_STRIDE, 64

_start:
    csrr    t0, 0xcc2               // core id
    csrr    t5, 0xcc0               // lane id
    bnez    t5, 2f                  // one store pair per core

    li      t1, RESULT_BASE
    slli    t2, t0, 6               // core_id * CORE_STRIDE
    add     t1, t1, t2

    li      t3, 0xC0DE0000
    or      t3, t3, t0
    sw      t3, 0(t1)
    // The D-cache is write-through at this shape; the fence orders the result
    // ahead of the flag so a set flag cannot describe an unwritten word.
    fence
    li      t4, 0xC0DE1000
    or      t4, t4, t0
    sw      t4, 4(t1)

2:  j       2b
