## p3_zybo.xdc - Zybo Z7-20 pin map (from Digilent Zybo-Z7-Master.xdc)
## same as the circuit document: JE = HC-12, JD = Nucleo / EPS Uno

## ---- Pmod JE : HC-12 (AXI UART Lite uart_hc12, 9600) ----
set_property -dict { PACKAGE_PIN V12 IOSTANDARD LVCMOS33 } [get_ports { hc12_tx }];   # JE1 -> HC-12 RXD
set_property -dict { PACKAGE_PIN W16 IOSTANDARD LVCMOS33 } [get_ports { hc12_rx }];   # JE2 <- HC-12 TXD
set_property -dict { PACKAGE_PIN J15 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[9] }]; # JE3 -> HC-12 SET

## ---- Pmod JD : Nucleo (uart_nuc, 115200) / EPS Uno (uart_eps, 9600) ----
set_property -dict { PACKAGE_PIN T14 IOSTANDARD LVCMOS33 } [get_ports { nuc_tx }];    # JD1 -> Nucleo PA10 (RX)
set_property -dict { PACKAGE_PIN T15 IOSTANDARD LVCMOS33 } [get_ports { nuc_rx }];    # JD2 <- Nucleo PA9 (TX)
set_property -dict { PACKAGE_PIN P14 IOSTANDARD LVCMOS33 } [get_ports { eps_tx }];    # JD3 -> EPS Uno D8 (AltSoftSerial RX)
set_property -dict { PACKAGE_PIN R14 IOSTANDARD LVCMOS33 } [get_ports { eps_rx }];    # JD4 <- EPS Uno D9 ( 1k/2k !)
set_property PULLUP true [get_ports { nuc_rx }]
set_property PULLUP true [get_ports { eps_rx }]
set_property PULLUP true [get_ports { hc12_rx }]

## ---- buttons (gpio_in[3:0]) / switches (gpio_in[7:4]) ----
set_property -dict { PACKAGE_PIN K18 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[0] }]; # BTN0 = fault inject
set_property -dict { PACKAGE_PIN P16 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[1] }]; # BTN1 = SAFE clear
set_property -dict { PACKAGE_PIN K19 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[2] }]; # BTN2 = fake fire (test)
set_property -dict { PACKAGE_PIN Y16 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[3] }]; # BTN3 = print status
set_property -dict { PACKAGE_PIN G15 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[4] }]; # SW0 = pretend pass (no ground)
set_property -dict { PACKAGE_PIN P15 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[5] }]; # SW1 = debug log
set_property -dict { PACKAGE_PIN W13 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[6] }]; # SW2 =
set_property -dict { PACKAGE_PIN T16 IOSTANDARD LVCMOS33 } [get_ports { gpio_in[7] }]; # SW3 =

## ---- LED (gpio_out[2:0] = LD0..LD2), LD3 = driven by PL watchdog ----
set_property -dict { PACKAGE_PIN M14 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[0] }]; # LD0 Nucleo connected
set_property -dict { PACKAGE_PIN M15 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[1] }]; # LD1 EPS connected
set_property -dict { PACKAGE_PIN G14 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[2] }]; # LD2
set_property -dict { PACKAGE_PIN D18 IOSTANDARD LVCMOS33 } [get_ports { wdt_led }];     # LD3 watchdog expired (SAFE)

## ---- RGB LED: LD5 = mode (G nominal, B low power, R safe), LD6 = pass (cyan) / alert (red) ----
set_property -dict { PACKAGE_PIN Y11 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[3] }]; # LD5 R
set_property -dict { PACKAGE_PIN T5  IOSTANDARD LVCMOS33 } [get_ports { gpio_out[4] }]; # LD5 G
set_property -dict { PACKAGE_PIN Y12 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[5] }]; # LD5 B
set_property -dict { PACKAGE_PIN V16 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[6] }]; # LD6 R
set_property -dict { PACKAGE_PIN F17 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[7] }]; # LD6 G
set_property -dict { PACKAGE_PIN M17 IOSTANDARD LVCMOS33 } [get_ports { gpio_out[8] }]; # LD6 B
