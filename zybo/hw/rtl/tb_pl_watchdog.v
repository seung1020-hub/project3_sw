`timescale 1ns / 1ps
module tb;
    reg clk = 0, resetn = 0; reg [1:0] ctrl = 0; wire expired, irq, led;
    pl_watchdog #(.TIMEOUT_CYCLES(100)) dut(.clk(clk), .resetn(resetn), .ctrl(ctrl), .expired(expired), .irq(irq), .led(led));
    always #5 clk = ~clk;
    integer i;
    initial begin
        #20 resetn = 1;
        for (i = 0; i < 10; i = i + 1) begin #500 ctrl[0] = ~ctrl[0]; end   // 50 cycles  kick
        if (expired) begin $display("FAIL: expired while kicking"); $finish; end
        #1500;                                                               // kick
        if (!expired) begin $display("FAIL: not expired"); $finish; end
        ctrl[1] = 1; #50 ctrl[1] = 0; #20;
        if (expired) begin $display("FAIL: clear"); $finish; end
        $display("PASS pl_watchdog"); $finish;
    end
endmodule
