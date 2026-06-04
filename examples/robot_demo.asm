; robot_demo.asm
; Simple 6502 control loop for the robot MMIO page.
; Load at $8000.

* = $8000

start:
    lda #$02        ; direction: right
    sta $FF00
    lda #$03        ; command bits: move + grab
    sta $FF01
wait_done:
    lda $FF01       ; world clears bits after processing one step
    and #$01
    bne wait_done
    jmp start
