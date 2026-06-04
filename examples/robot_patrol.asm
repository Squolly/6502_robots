; robot_patrol.asm
; More advanced robot behavior:
; - move continuously
; - turn right on blocked movement (status bit0)
; - grab if an item is on the current tile (sensor at $FF13)
; - drop every 16 steps to exercise inventory flow
;
; Assemble with:
;   64tass --flat -o robot_patrol.bin examples/robot_patrol.asm

* = $8000

dir      = $0010
step_ctr = $0011

start:
    lda #$02        ; start facing right
    sta dir
    lda #$00
    sta step_ctr

main_loop:
    lda dir
    sta $FF00       ; direction register
    lda #$01
    sta $FF01       ; command: move
    jsr wait_move_done

    lda $FF02       ; status flags from world
    and #$01        ; move failed?
    beq check_item
    jsr rotate_right

check_item:
    lda $FF13       ; item sensor at current tile
    beq maybe_drop
    lda #$02
    sta $FF01       ; command: grab
    jsr wait_any_cmd_done

maybe_drop:
    inc step_ctr
    lda step_ctr
    and #$0F
    bne main_loop
    lda #$04
    sta $FF01       ; command: drop
    jsr wait_any_cmd_done
    jmp main_loop

wait_move_done:
    lda $FF01
    and #$01
    bne wait_move_done
    rts

wait_any_cmd_done:
    lda $FF01
    bne wait_any_cmd_done
    rts

rotate_right:
    lda dir
    cmp #$04
    bcc not_left
    lda #$01
    sta dir
    rts
not_left:
    inc dir
    rts
