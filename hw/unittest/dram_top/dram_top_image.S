    .section .text
    .globl _start

// Smoke image for the DRAM-enabled Vortex top.
//
// The single active thread writes two words into the DRAM window, reads the
// second word back, and publishes the read value and a completion marker
// through the external test-SRAM path. The bench checks both the PHY command
// stream and the result words, so the write and read paths both cross the
// top-level attach.

    .set DRAM_WRITE_ADDR, 0x40000000
    .set DRAM_READ_ADDR,  0x40000040
    .set RESULT_BASE,     0x80002000

_start:
    li      t0, DRAM_WRITE_ADDR
    li      t1, 0x11223344
    sw      t1, 0(t0)

    li      t2, DRAM_READ_ADDR
    li      t3, 0x5a5a1234
    sw      t3, 0(t2)
    fence   iorw, iorw
    lw      t4, 0(t2)
    fence   iorw, iorw

    // Two reads of the first block: the bench corrupts one data bit before the
    // first read (corrected) and a second bit before the second read
    // (uncorrected). The first result must still be the written value.
    lw      a2, 0(t0)
    fence   iorw, iorw
    lw      a3, 0(t0)
    fence   iorw, iorw

    li      t5, RESULT_BASE
    sw      t1, 0(t5)
    sw      t4, 4(t5)
    sw      a2, 12(t5)
    fence   iorw, iorw
    li      t6, 0x600d0000
    sw      t6, 8(t5)
    fence   iorw, iorw

2:  j       2b
