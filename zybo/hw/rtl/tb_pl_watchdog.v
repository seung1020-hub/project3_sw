`timescale 1ns / 1ps
// tb_pl_watchdog.v - simulation for pl_watchdog (global + per-task channels) and pl_trace
module tb;
    reg clk = 0, resetn = 0;
    reg [9:0] ctrl = 0;
    wire [8:0] status; wire irq, led;
    reg [9:0] tctrl = 0; wire [31:0] tdata;
    pl_watchdog #(.TIMEOUT_CYCLES(100), .NTASK(8)) dut(.clk(clk), .resetn(resetn), .ctrl(ctrl), .status(status), .irq(irq), .led(led));
    pl_trace #(.CYCLES_PER_US(10)) tr(.clk(clk), .resetn(resetn), .ctrl(tctrl), .data(tdata));
    always #5 clk = ~clk;
    integer i;
    initial begin
        #20 resetn = 1;
        // all channels kicked every 50 cycles -> nothing expires
        for (i = 0; i < 10; i = i + 1) begin #500 ctrl[0] = ~ctrl[0]; ctrl[9:2] = ~ctrl[9:2]; end
        if (status != 0) begin $display("FAIL: expired while kicking (status=%b)", status); $finish; end
        // stop task 3 only (ctrl[5]); keep global and others
        for (i = 0; i < 4; i = i + 1) begin #500 ctrl[0] = ~ctrl[0]; ctrl[9:6] = ~ctrl[9:6]; ctrl[4:2] = ~ctrl[4:2]; end
        if (status[0]) begin $display("FAIL: global expired"); $finish; end
        if (status[4] !== 1'b1 || status[8:5] != 0 || status[3:1] != 0) begin $display("FAIL: task3 flag (status=%b)", status); $finish; end
        // stop global kick
        #1500;
        if (!status[0] || !irq || !led) begin $display("FAIL: global not expired"); $finish; end
        ctrl[1] = 1; #50 ctrl[1] = 0; #20;
        if (status != 0) begin $display("FAIL: clear (status=%b)", status); $finish; end
        // trace: task 2 for 300 ns (30 cycles = 3 us), task 5 for 500 ns
        tctrl[9] = 1; #50 tctrl[9] = 0; #50;
        tctrl[3:0] = 2; #300 tctrl[3:0] = 5; #500 tctrl[3:0] = 0; #50;
        tctrl[8:4] = 2;  #30; if (tdata < 2 || tdata > 4) begin $display("FAIL: trace task2=%0d", tdata); $finish; end
        tctrl[8:4] = 5;  #30; if (tdata < 4 || tdata > 6) begin $display("FAIL: trace task5=%0d", tdata); $finish; end
        tctrl[8:4] = 16; #30; if (tdata < 2) begin $display("FAIL: switches=%0d", tdata); $finish; end
        $display("PASS pl_watchdog + pl_trace"); $finish;
    end
endmodule
