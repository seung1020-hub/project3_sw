# build_hw.tcl - Vivado (PL)
#  : vivado -mode batch -source build_hw.tcl   (build.bat  )
#  : ../out/p3_zybo.xsa (bitstream ), ../out/p3_zybo.bit
#  lecture 13  (Block Design -> PS7 -> Block Automation -> Wrapper -> Bitstream -> Export XSA)   .
set here   [file normalize [file dirname [info script]]]
set proj   p3_zybo_hw
set projdir [file normalize "$here/../build_vivado"]
set outdir  [file normalize "$here/../out"]
file mkdir $outdir

puts "P3_HW: Vivado [version -short]"
create_project $proj $projdir -part xc7z020clg400-1 -force

# Zybo Z7-20     (lecture 11/13  )
set bp [lindex [get_board_parts -quiet -latest_file_version {*zybo-z7-20*}] 0]
if {$bp ne ""} {
    set_property board_part $bp [current_project]
    puts "P3_HW: board_part = $bp"
} else {
    puts "P3_HW_WARN: Zybo Z7-20 board file not found. PS7 DDR/MIO preset may be wrong -> docs E-ZYB-BOARD"
}

add_files -norecurse [list "$here/rtl/pl_watchdog.v" "$here/rtl/pl_trace.v"]
# paths are wrapped in [list] so a folder name with spaces stays one file
add_files -fileset constrs_1 -norecurse [list "$here/p3_zybo.xdc"]
update_compile_order -fileset sources_1

create_bd_design "p3_bd"

# IP   Vivado
proc ipv {name} {
    set d [lindex [lsort -decreasing [get_ipdefs -all "xilinx.com:ip:${name}:*"]] 0]
    if {$d eq ""} { puts "P3_HW_ERROR: IP $name not found"; exit 1 }
    return $d
}

# ---- PS7 ----
set ps [create_bd_cell -type ip -vlnv [ipv processing_system7] processing_system7_0]
apply_bd_automation -rule xilinx.com:bd_rule:processing_system7 -config {make_external "FIXED_IO, DDR" apply_board_preset "1" Master "Disable" Slave "Disable"} $ps
set_property -dict [list CONFIG.PCW_USE_FABRIC_INTERRUPT {1} CONFIG.PCW_IRQ_F2P_INTR {1} CONFIG.PCW_FPGA0_PERIPHERAL_FREQMHZ {100}] $ps

# ---- AXI UART Lite x3 ----
set u1 [create_bd_cell -type ip -vlnv [ipv axi_uartlite] uart_hc12]
set_property -dict [list CONFIG.C_BAUDRATE {9600}] $u1
set u2 [create_bd_cell -type ip -vlnv [ipv axi_uartlite] uart_nuc]
set_property -dict [list CONFIG.C_BAUDRATE {115200}] $u2
set u3 [create_bd_cell -type ip -vlnv [ipv axi_uartlite] uart_eps]
set_property -dict [list CONFIG.C_BAUDRATE {9600}] $u3

# ---- AXI GPIO: gpio_io (ch1  8 = 4+4, ch2  10 = LED3 + RGB6 + HC12 SET) ----
set g1 [create_bd_cell -type ip -vlnv [ipv axi_gpio] gpio_io]
set_property -dict [list CONFIG.C_GPIO_WIDTH {8} CONFIG.C_ALL_INPUTS {1} CONFIG.C_IS_DUAL {1} CONFIG.C_GPIO2_WIDTH {10} CONFIG.C_ALL_OUTPUTS_2 {1} CONFIG.C_DOUT_DEFAULT_2 {0x00000200}] $g1
# ---- AXI GPIO: gpio_wdt (ch1 out 10 = [0] kick [1] clear [9:2] task kicks, ch2 in 9 = [0] expired [8:1] task expired) ----
set g2 [create_bd_cell -type ip -vlnv [ipv axi_gpio] gpio_wdt]
set_property -dict [list CONFIG.C_GPIO_WIDTH {10} CONFIG.C_ALL_OUTPUTS {1} CONFIG.C_IS_DUAL {1} CONFIG.C_GPIO2_WIDTH {9} CONFIG.C_ALL_INPUTS_2 {1}] $g2
# ---- AXI GPIO: gpio_trace (ch1 out 10 = [3:0] task no. [8:4] select [9] clear, ch2 in 32 = data) ----
set g3 [create_bd_cell -type ip -vlnv [ipv axi_gpio] gpio_trace]
set_property -dict [list CONFIG.C_GPIO_WIDTH {10} CONFIG.C_ALL_OUTPUTS {1} CONFIG.C_IS_DUAL {1} CONFIG.C_GPIO2_WIDTH {32} CONFIG.C_ALL_INPUTS_2 {1}] $g3

# ---- AXI   (interconnect + reset  ) ----
foreach s {uart_hc12 uart_nuc uart_eps gpio_io gpio_wdt gpio_trace} {
    apply_bd_automation -rule xilinx.com:bd_rule:axi4 -config [list Clk_master {Auto} Clk_slave {Auto} Clk_xbar {Auto} Master {/processing_system7_0/M_AXI_GP0} Slave "/$s/S_AXI" intc_ip {Auto} master_apm {0}] [get_bd_intf_pins $s/S_AXI]
}

# ---- PL watchdog (RTL ) ----
set wdt [create_bd_cell -type module -reference pl_watchdog pl_watchdog_0]
set rst [lindex [get_bd_cells -filter {VLNV =~ "*proc_sys_reset*"}] 0]
connect_bd_net [get_bd_pins processing_system7_0/FCLK_CLK0] [get_bd_pins pl_watchdog_0/clk]
connect_bd_net [get_bd_pins $rst/peripheral_aresetn] [get_bd_pins pl_watchdog_0/resetn]
connect_bd_net [get_bd_pins gpio_wdt/gpio_io_o] [get_bd_pins pl_watchdog_0/ctrl]
connect_bd_net [get_bd_pins pl_watchdog_0/status] [get_bd_pins gpio_wdt/gpio2_io_i]

# ---- PL trace (RTL, v1.1) ----
set trc [create_bd_cell -type module -reference pl_trace pl_trace_0]
connect_bd_net [get_bd_pins processing_system7_0/FCLK_CLK0] [get_bd_pins pl_trace_0/clk]
connect_bd_net [get_bd_pins $rst/peripheral_aresetn] [get_bd_pins pl_trace_0/resetn]
connect_bd_net [get_bd_pins gpio_trace/gpio_io_o] [get_bd_pins pl_trace_0/ctrl]
connect_bd_net [get_bd_pins pl_trace_0/data] [get_bd_pins gpio_trace/gpio2_io_i]

# ---- : IRQ_F2P[0]=hc12(61) [1]=nuc(62) [2]=eps(63) [3]=wdt(64) ----
set cc [create_bd_cell -type ip -vlnv [ipv xlconcat] irq_concat]
set_property -dict [list CONFIG.NUM_PORTS {4}] $cc
connect_bd_net [get_bd_pins uart_hc12/interrupt] [get_bd_pins irq_concat/In0]
connect_bd_net [get_bd_pins uart_nuc/interrupt]  [get_bd_pins irq_concat/In1]
connect_bd_net [get_bd_pins uart_eps/interrupt]  [get_bd_pins irq_concat/In2]
connect_bd_net [get_bd_pins pl_watchdog_0/irq]   [get_bd_pins irq_concat/In3]
connect_bd_net [get_bd_pins irq_concat/dout] [get_bd_pins processing_system7_0/IRQ_F2P]

# ----   ----
create_bd_port -dir O hc12_tx;  connect_bd_net [get_bd_ports hc12_tx] [get_bd_pins uart_hc12/tx]
create_bd_port -dir I hc12_rx;  connect_bd_net [get_bd_ports hc12_rx] [get_bd_pins uart_hc12/rx]
create_bd_port -dir O nuc_tx;   connect_bd_net [get_bd_ports nuc_tx]  [get_bd_pins uart_nuc/tx]
create_bd_port -dir I nuc_rx;   connect_bd_net [get_bd_ports nuc_rx]  [get_bd_pins uart_nuc/rx]
create_bd_port -dir O eps_tx;   connect_bd_net [get_bd_ports eps_tx]  [get_bd_pins uart_eps/tx]
create_bd_port -dir I eps_rx;   connect_bd_net [get_bd_ports eps_rx]  [get_bd_pins uart_eps/rx]
create_bd_port -dir I -from 7 -to 0 gpio_in;  connect_bd_net [get_bd_ports gpio_in]  [get_bd_pins gpio_io/gpio_io_i]
create_bd_port -dir O -from 9 -to 0 gpio_out; connect_bd_net [get_bd_ports gpio_out] [get_bd_pins gpio_io/gpio2_io_o]
create_bd_port -dir O wdt_led;  connect_bd_net [get_bd_ports wdt_led] [get_bd_pins pl_watchdog_0/led]

assign_bd_address
regenerate_bd_layout
validate_bd_design
save_bd_design

#
foreach seg [get_bd_addr_segs -of_objects [get_bd_addr_spaces processing_system7_0/Data]] {
    puts "P3_HW_ADDR: [get_property NAME $seg] = [get_property OFFSET $seg]"
}

set bdfile [get_files p3_bd.bd]
generate_target all $bdfile
set wrapper [make_wrapper -files $bdfile -top]
add_files -norecurse [list $wrapper]
set_property top p3_bd_wrapper [current_fileset]
update_compile_order -fileset sources_1

launch_runs impl_1 -to_step write_bitstream -jobs 4
wait_on_run impl_1
if {[get_property PROGRESS [get_runs impl_1]] ne "100%"} {
    puts "P3_HW_ERROR: implementation failed. Open $projdir/$proj.xpr and check Messages -> docs E-ZYB-BIT"
    exit 1
}
set bit [lindex [glob -nocomplain $projdir/$proj.runs/impl_1/*.bit] 0]
file copy -force $bit "$outdir/p3_zybo.bit"
write_hw_platform -fixed -include_bit -force -file "$outdir/p3_zybo.xsa"
puts "P3_HW_DONE: $outdir/p3_zybo.xsa"
