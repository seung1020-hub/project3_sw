// pl_trace.v - hardware trace of FreeRTOS scheduling (v1.1)
//  FreeRTOS trace hook (traceTASK_SWITCHED_IN) writes the running task number to ctrl[3:0]
//  every time the scheduler switches tasks. The PL measures, without using the CPU:
//    - run time of each task number 0..15 in microseconds (32-bit accumulators)
//    - number of task switches
//  Read: PS writes the select value to ctrl[8:4] and reads data:
//    sel 0..15 = run time (us) of task number sel, sel 16 = switch count, sel 17 = total time (us)
//  ctrl[9] = 1 clears all counters.
`timescale 1ns / 1ps
module pl_trace #(
    parameter integer CYCLES_PER_US = 100            // 100 MHz FCLK
)(
    input  wire        clk,
    input  wire        resetn,
    input  wire [9:0]  ctrl,      // [3:0] current task number, [8:4] read select, [9] clear
    output reg  [31:0] data
);
    reg [3:0]  id_s0, id_s1, id_prev;
    reg [1:0]  clr_s;
    reg [7:0]  pre;
    reg [31:0] acc [0:15];
    reg [31:0] switches, total;
    integer k;

    always @(posedge clk) begin
        if (!resetn) begin
            id_s0 <= 0; id_s1 <= 0; id_prev <= 0; clr_s <= 0; pre <= 0;
            switches <= 0; total <= 0;
            for (k = 0; k < 16; k = k + 1) acc[k] <= 0;
        end else begin
            id_s0 <= ctrl[3:0]; id_s1 <= id_s0; id_prev <= id_s1;
            clr_s <= {clr_s[0], ctrl[9]};
            if (clr_s[1]) begin
                pre <= 0; switches <= 0; total <= 0;
                for (k = 0; k < 16; k = k + 1) acc[k] <= 0;
            end else begin
                if (id_s1 != id_prev) switches <= switches + 1;
                if (pre == CYCLES_PER_US - 1) begin
                    pre <= 0;
                    acc[id_s1] <= acc[id_s1] + 1;
                    total <= total + 1;
                end else begin
                    pre <= pre + 1;
                end
            end
        end
    end

    always @(posedge clk) begin
        case (ctrl[8:4])
            5'd16:   data <= switches;
            5'd17:   data <= total;
            default: data <= acc[ctrl[7:4]];
        endcase
    end
endmodule
