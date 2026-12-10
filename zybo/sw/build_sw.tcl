# build_sw.tcl - Vitis(xsct) FreeRTOS platform + app
#  : xsct build_sw.tcl   (build.bat  )
#  lecture 13  (Platform Project -> freertos10_xilinx -> Application Project -> Build)   .
set here  [file normalize [file dirname [info script]]]
set root  [file normalize "$here/.."]
set ws    "$root/build_vitis"
set xsa   "$root/out/p3_zybo.xsa"
set src   "$here/src"
if {![file exists $xsa]} { puts "P3_SW_ERROR: $xsa not found. Run hardware step first -> docs E-ZYB-XSA"; exit 1 }

file delete -force $ws
setws $ws
puts "P3_SW: creating platform (freertos10_xilinx)"
platform create -name p3_platform -hw $xsa -proc ps7_cortexa9_0 -os freertos10_xilinx -out $ws
platform write
set dom ""
foreach d [domain list] { if {[string match "*freertos*" $d]} { set dom $d } }
if {$dom eq ""} { set dom freertos10_xilinx_domain }
catch { domain active $dom }
# 1 ms tick,  heap
catch { bsp config tick_rate 1000 }
catch { bsp config total_heap_size 262144 }
catch { bsp config max_priorities 8 }
catch { bsp regenerate }
platform generate
puts "P3_SW: domain = $dom"

if {[catch { app create -name p3_zybo -platform p3_platform -domain $dom -template {Empty Application(C)} } e]} {
    puts "P3_SW_WARN: Empty template failed ($e), using FreeRTOS Hello World and removing its source"
    app create -name p3_zybo -platform p3_platform -domain $dom -template {FreeRTOS Hello World}
    foreach f [glob -nocomplain "$ws/p3_zybo/src/freertos_hello_world.c"] { file delete $f }
}
importsources -name p3_zybo -path $src
app build -name p3_zybo
set elf [lindex [glob -nocomplain "$ws/p3_zybo/Debug/p3_zybo.elf" "$ws/p3_zybo/Release/p3_zybo.elf"] 0]
if {$elf eq ""} { puts "P3_SW_ERROR: build failed, see messages above -> docs E-ZYB-SW"; exit 1 }
file copy -force $elf "$root/out/p3_zybo.elf"
set ps7 [lindex [glob -nocomplain "$ws/p3_platform/hw/ps7_init.tcl" "$ws/p3_platform/export/p3_platform/hw/ps7_init.tcl"] 0]
if {$ps7 ne ""} { file copy -force $ps7 "$root/out/ps7_init.tcl" }
puts "P3_SW_DONE: $root/out/p3_zybo.elf"
