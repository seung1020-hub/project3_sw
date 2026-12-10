// pl_watchdog.v - hardware watchdog in the PL (FPGA)
//  The PS software toggles ctrl[0] (kick) only when ALL FreeRTOS tasks are alive.
//  Each toggle resets the counter. If no toggle for TIMEOUT_CYCLES -> expired=1 (sticky):
//    LD3 turns on (directly, no software) and an interrupt goes to the PS (IRQ_F2P[3] = 64).
//  ctrl[1] (clear) = 1 releases expired (PS writes it when the ground sends SAFE_CLEAR).
//  Works even if the CPU is stuck, because it is separate hardware.
`timescale 1ns / 1ps
module pl_watchdog #(
    parameter integer TIMEOUT_CYCLES = 50_000_000   // 100 MHz  0.5 s
)(
    input  wire       clk,
    input  wire       resetn,
    input  wire [1:0] ctrl,      // [0] kick , [1] clear (1 = )
    output reg        expired,   // GPIO
    output wire       irq,       // PS  (level high)
    output wire       led        // LD3
);
    reg [1:0]  kick_sync;
    reg [1:0]  clr_sync;
    reg [31:0] cnt;
    reg        kick_prev;

    always @(posedge clk) begin
        if (!resetn) begin
            kick_sync <= 2'b00; clr_sync <= 2'b00;
            kick_prev <= 1'b0;  cnt <= 32'd0; expired <= 1'b0;
        end else begin
            kick_sync <= {kick_sync[0], ctrl[0]};
            clr_sync  <= {clr_sync[0],  ctrl[1]};
            kick_prev <= kick_sync[1];
            if (clr_sync[1]) begin
                expired <= 1'b0;
                cnt     <= 32'd0;
            end else if (kick_sync[1] != kick_prev) begin
                cnt <= 32'd0;                       // kick
            end else if (!expired) begin
                if (cnt >= TIMEOUT_CYCLES - 1) expired <= 1'b1;
                else cnt <= cnt + 32'd1;
            end
        end
    end
    assign irq = expired;
    assign led = expired;
endmodule
