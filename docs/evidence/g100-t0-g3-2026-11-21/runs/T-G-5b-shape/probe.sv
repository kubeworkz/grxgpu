`include "VX_define.vh"

// Reports the parameter values the frozen shape elaborates to. The message is
// emitted as an elaboration-time user fatal: a plain $display would only run
// in simulation, and the values are what the tool computes while elaborating,
// which is exactly the claim being checked.
module shape_probe import VX_gpu_pkg::*; ();
    if (1) begin : g_report
        $fatal(1, "SHAPE NUM_SOCKETS=%0d L2_MEM_PORTS=%0d L2_NUM_REQS=%0d L1_MEM_PORTS=%0d L2_SECTOR_SIZE=%0d DCACHE_WRITEBACK=%0d",
            NUM_SOCKETS, L2_MEM_PORTS, L2_NUM_REQS, L1_MEM_PORTS, L2_SECTOR_SIZE,
            `VX_CFG_DCACHE_WRITEBACK);
    end
endmodule
