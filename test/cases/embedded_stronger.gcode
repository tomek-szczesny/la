; A weak long cut with a strong short cut strictly inside it.
; The strong cut wins the middle, so the weak one becomes two stubs with the
; gap where the overlap was. The old code unioned everything into one S100
; line and lost the S1000 entirely.
; Note the order: stub, stub, then the buried cut. Input order is preserved.
G21
G90
G0 X0 Y0
G1 X50 Y0 S100 F400
G0 X15 Y0
G1 X35 Y0 S1000 F400
M2
