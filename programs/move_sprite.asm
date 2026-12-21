; Interactive graphics demo: move the XOR-drawn smiley with Git-backed WASD input.
; R0 = X position, R1 = Y position, R2 = last key, R3 = key compare / step (2px), R4 = zero

start:
    CLS
    LDI R0, 28              ; X = 28
    LDI R1, 12              ; Y = 12
    LDI R3, 2               ; Movement step = 2 pixels
    LDI R6, LOW(smiley)
    LDI R7, HIGH(smiley)
    DRAW R0, R1, 8          ; Initial draw

loop:
    INKEY R2                ; R2 = KEY_CODE; Z=0 if new key pressed, Z=1 if idle
    JZ loop                 ; Keep polling if no new key pressed

    ; Erase sprite at old (R0, R1) via XOR
    DRAW R0, R1, 8

    ; Check 'W' (0x57 = 87) -> Y -= 2
    LDI R4, 0x57
    SUB R4, R2
    JZ move_up

    ; Check 'S' (0x53 = 83) -> Y += 2
    LDI R4, 0x53
    SUB R4, R2
    JZ move_down

    ; Check 'A' (0x41 = 65) -> X -= 2
    LDI R4, 0x41
    SUB R4, R2
    JZ move_left

    ; Check 'D' (0x44 = 68) -> X += 2
    LDI R4, 0x44
    SUB R4, R2
    JZ move_right

    JMP redraw

move_up:
    SUB R1, R3
    JMP redraw

move_down:
    ADD R1, R3
    JMP redraw

move_left:
    SUB R0, R3
    JMP redraw

move_right:
    ADD R0, R3

redraw:
    DRAW R0, R1, 8          ; Draw sprite at new (R0, R1)
    JMP loop

; Sprite data follows the assembled instructions.
smiley:
    .db 0x3C, 0x42, 0xA5, 0x81, 0xA5, 0x99, 0x42, 0x3C
