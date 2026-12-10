// pl_watchdog.v - hardware watchdog in the PL (FPGA)
//  Global channel (v1.0):
//    The PS software toggles ctrl[0] (kick) only when ALL FreeRTOS tasks are alive.
//    Each toggle resets the counter. If no toggle for TIMEOUT_CYCLES -> expired=1 (sticky):
//    LD3 turns on (directly, no software) and an interrupt goes to the PS (IRQ_F2P[3] = 64).
//  Per-task channels (v1.1):
//    ctrl[2+i] is toggled by task i itself each time it runs. If channel i is not toggled for
//    TIMEOUT_CYCLES, status[1+i] = 1 (sticky). The PS reads these flags to know WHICH task stopped,
//    even when the supervisor task itself is stuck.
//  ctrl[1] (clear) = 1 releases all expired flags (PS writes it when the ground sends SAFE_CLEAR).
//  Works even if the CPU is stuck, because it is separate hardware.
`timescale 1ns / 1ps
module pl_watchdog #(
    parameter integer TIMEOUT_CYCLES = 50_000_000,   // 100 MHz -> 0.5 s
    parameter integer NTASK = 8
)(
    input  wire             clk,
    input  wire             resetn,
    input  wire [NTASK+1:0] ctrl,      // [0] kick toggle, [1] clear (1 = clear), [2+i] task i kick toggle
    output wire [NTASK:0]   status,    // [0] global expired, [1+i] task i expired
    output wire             irq,       // to PS (level high)
    output wire             led        // LD3
);
    reg [1:0]  kick_sync, clr_sync;
    reg [31:0] cnt;
    reg        kick_prev, expired;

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

    // ---- per-task channels ----
    wire [NTASK-1:0] task_expired;
    genvar i;
    generate
        for (i = 0; i < NTASK; i = i + 1) begin : ch
            reg [1:0]  s;
            reg        prev, exp_r;
            reg [31:0] c;
            always @(posedge clk) begin
                if (!resetn) begin
                    s <= 2'b00; prev <= 1'b0; c <= 32'd0; exp_r <= 1'b0;
                end else begin
                    s    <= {s[0], ctrl[2 + i]};
                    prev <= s[1];
                    if (clr_sync[1]) begin
                        exp_r <= 1'b0; c <= 32'd0;
                    end else if (s[1] != prev) begin
                        c <= 32'd0;
                    end else if (!exp_r) begin
                        if (c >= TIMEOUT_CYCLES - 1) exp_r <= 1'b1;
                        else c <= c + 32'd1;
                    end
                end
            end
            assign task_expired[i] = exp_r;
        end
    endgenerate

    assign status = {task_expired, expired};
    assign irq = expired;
    assign led = expired;
endmodule
