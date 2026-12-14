    .section .rodata.phosphor_notices, "a"
    .globl phosphor_notices
phosphor_notices:
    .incbin "licenses/PSL1GHT-MIT.txt"
    .byte 0
    .incbin "licenses/Phosphor-Bitmap-Font-OFL.txt"
    .byte 0
    .incbin "licenses/Newlib-1.20.0.txt"
    .byte 0
