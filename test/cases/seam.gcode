; Two cuts on the same line, end to end, different power.
; They only touch at an endpoint, so they must both survive.
; This is the case the old code got wrong: it merged straight through the seam
; and threw the S255 cut away.
G21
G90
G0 X0 Y0
G1 X10 Y0 S100 F400
G1 X20 Y0 S255 F400
M2
