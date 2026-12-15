; hello_sprite.asm — Draws a 8x8 smiley sprite at (28, 12) on the 64x32 screen

start:
    CLS                     ; Clear vram.bin
    LDI R0, 28              ; X = 28 (center of 64px screen)
    LDI R1, 12              ; Y = 12 (center of 32px screen)

    ; Load 16-bit address of `smiley` label into R6 (lo) and R7 (hi)
    LDI R6, 0x18            ; Low byte of smiley address (0x0218)
    LDI R7, 0x02            ; High byte of smiley address

    DRAW R0, R1, 8          ; Blit 8-row sprite into vram.bin
    HALT                    ; Stop CPU cleanly

smiley:
    .db 0x3C                ; ..XXXX..
    .db 0x42                ; .X....X.
    .db 0xA5                ; X.X..X.X
    .db 0x81                ; X......X
    .db 0xA5                ; X.X..X.X
    .db 0x99                ; X..XX..X
    .db 0x42                ; .X....X.
    .db 0x3C                ; ..XXXX..
