; Overlapping cuts with identical S and F. They produce the same result wherever
; they meet, so they join into a single line instead of cutting twice.
G21
G90
G0 X0 Y0
G1 X30 Y0 S1000 F400
G1 X20 Y0 S1000 F400
M2
