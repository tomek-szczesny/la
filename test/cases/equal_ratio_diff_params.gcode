; Same s/f rate but different S and F, so this is NOT a merge case.
; Rates tie, so the gentler feed (F400) keeps the contested region.
G21
G90
G0 X0 Y0
G1 X30 Y0 S200 F400
G1 X20 Y0 S300 F600
M2
