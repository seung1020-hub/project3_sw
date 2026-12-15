# build_sw.tcl - Vitis(xsct) FreeRTOS platform + app
#  : xsct build_sw.tcl   (build.bat  )
#  lecture 13  (Platform Project -> freertos10_xilinx -> Application Project -> Build)   .
set here  [file normalize [file dirname [info script]]]
set root  [file normalize "$here/.."]
set ws    "$root/build_vitis"
# Vitis make cannot build in a folder whose path has spaces -> use C:/p3_build_vitis instead
if {[string first " " $ws] >= 0} {
    set ws "C:/p3_build_vitis"
    puts "P3_SW: path has spaces, Vitis workspace = $ws"
}
set xsa   "$root/out/p3_zybo.xsa"
set src   "$here/src"
# v1.3: a fresh GitHub download has no zybo/out (gitignored) -> copy the hardware files (xsa, bit, ps7_init)
#  from prebuilt/zybo so 'build.bat sw' works without the Vivado step (run full build.bat only after pin/PL changes)
set pre "[file normalize "$root/../prebuilt/zybo"]"
if {![file exists $xsa] && [file exists "$pre/p3_zybo.xsa"]} {
    file mkdir "$root/out"
    foreach f {p3_zybo.xsa p3_zybo.bit ps7_init.tcl} {
        if {[file exists "$pre/$f"]} { file copy -force "$pre/$f" "$root/out/$f" }
    }
    puts "P3_SW: out/ had no hardware files -> copied p3_zybo.xsa, p3_zybo.bit, ps7_init.tcl from prebuilt/zybo"
}
if {![file exists $xsa]} { puts "P3_SW_ERROR: $xsa not found. Run hardware step first -> docs E-ZYB-XSA"; exit 1 }

file delete -force $ws
setws $ws
puts "P3_SW: creating platform (freertos10_xilinx)"
platform create -name p3_platform -hw $xsa -proc ps7_cortexa9_0 -os freertos10_xilinx -out $ws
platform write
set dom ""
# domain list prints a table (name, os, ...), so take the token that is a domain name
#  (the active domain is printed with a leading "*")
foreach d [domain list] { if {[string match "*freertos*_domain" $d]} { set dom [string trimleft $d "*"]; break } }
if {$dom eq ""} { set dom freertos10_xilinx_domain }
catch { domain active $dom }
# 1 ms tick,  heap
catch { bsp config tick_rate 1000 }
catch { bsp config total_heap_size 262144 }
catch { bsp config max_priorities 8 }
catch { bsp config use_trace_facility true }
catch { bsp config use_tickless_idle false }
catch { bsp config message_buffer true }
catch { bsp regenerate }
platform generate

# v1.1: FreeRTOS trace hook -> PL hardware trace (pl_trace.v)
#  BSP FreeRTOSConfig.h has no option for traceTASK_SWITCHED_IN, so append it to every copy and rebuild the BSP.
proc p3_find {dir name} {
    set out {}
    foreach f [glob -nocomplain -directory $dir -types f $name] { lappend out $f }
    foreach d [glob -nocomplain -directory $dir -types d *] { set out [concat $out [p3_find $d $name]] }
    return $out
}
set hook "\n/* P3 v1.1: hardware trace hook (added by build_sw.tcl) */\n#ifndef __ASSEMBLER__\n#ifndef P3_TRACE_HOOK\n#define P3_TRACE_HOOK\nextern void p3_trace_switched_in(unsigned long n);\n#define traceTASK_SWITCHED_IN() p3_trace_switched_in((unsigned long)pxCurrentTCB->uxTaskNumber)\n#endif\n#endif\n#ifndef INCLUDE_uxTaskGetStackHighWaterMark\n#define INCLUDE_uxTaskGetStackHighWaterMark 1\n#endif\n"
set npatched 0
foreach f [p3_find "$ws/p3_platform" FreeRTOSConfig.h] {
    set fd [open $f r]; set txt [read $fd]; close $fd
    if {[string first "P3_TRACE_HOOK" $txt] < 0} {
        set fd [open $f a]; puts $fd $hook; close $fd
        incr npatched
    }
}
puts "P3_SW: trace hook added to $npatched FreeRTOSConfig.h file(s)"
if {$npatched == 0} { puts "P3_SW_WARN: FreeRTOSConfig.h not found -> hardware trace shows task 0 only (other features work)" }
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
