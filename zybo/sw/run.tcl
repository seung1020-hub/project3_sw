# run.tcl - Zybo bitstream +    (JTAG,  JP5 = JTAG)
#  : xsct run.tcl   (run.bat  ). Vitis 'Program Device' + 'Run As'   .
set root [file normalize "[file dirname [info script]]/.."]
set bit "$root/out/p3_zybo.bit"
set xsa "$root/out/p3_zybo.xsa"
set elf "$root/out/p3_zybo.elf"
set ps7 "$root/out/ps7_init.tcl"
# no local build -> use the files in prebuilt/zybo
if {![file exists $elf]} {
    set pre [file normalize "$root/../prebuilt/zybo"]
    set bit "$pre/p3_zybo.bit"; set xsa "$pre/p3_zybo.xsa"; set elf "$pre/p3_zybo.elf"; set ps7 "$pre/ps7_init.tcl"
    puts "P3_RUN: using prebuilt files in $pre"
}
foreach f [list $bit $xsa $elf $ps7] { if {![file exists $f]} { puts "P3_RUN_ERROR: missing $f -> run build.bat first (docs E-ZYB-RUN)"; exit 1 } }
if {[catch { connect } e]} { puts "P3_RUN_ERROR: no JTAG ($e). USB cable on PROG/UART port? power switch ON? driver? -> docs E-ZYB-JTAG"; exit 1 }
targets -set -nocase -filter {name =~ "APU*"}
rst -system
after 2000
puts "P3_RUN: programming FPGA (PL)..."
fpga -file $bit
targets -set -nocase -filter {name =~ "APU*"}
loadhw -hw $xsa -mem-ranges [list {0x40000000 0xbfffffff}] -regs
configparams force-mem-access 1
source $ps7
ps7_init
ps7_post_config
targets -set -nocase -filter {name =~ "*A9*#0"}
puts "P3_RUN: downloading $elf"
dow $elf
configparams force-mem-access 0
con
puts "P3_RUN_DONE: program running. Open serial terminal (COM port of Zybo, 115200) to see logs."
