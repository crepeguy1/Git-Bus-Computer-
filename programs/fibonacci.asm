; Demo for the 8-bit CPU: compute ten Fibonacci values into RAM at 0x0300..0x0309.
; R0 = previous, R1 = current, R2 = temporary, R3 = count,
; R4 = limit, R5 = one, R6:R7 = output pointer.

start:
    LDI R0, 0
    LDI R1, 1
    LDI R3, 0
    LDI R4, 10
    LDI R5, 1
    LDI R6, 0x00
    LDI R7, 0x03

loop:
    MOV R2, R0
    STORER R0, R6, R7
    ADD R6, R5
    MOV R0, R1
    ADD R1, R2
    ADD R3, R5
    MOV R2, R3
    SUB R2, R4
    JNZ loop
    HALT
