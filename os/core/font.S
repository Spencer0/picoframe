// The baked glyph pixels. Works for the frame, Windows and bare metal alike.
    .data
    .globl font_bin
    .p2align 4
font_bin:
    .incbin "font.bin"

// And whom to trust on the internet, for tls.c.
    .globl roots
roots:
    .incbin "roots.bin"
