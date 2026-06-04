; robot_scavenger.asm
; Scanner-driven collector behavior:
; 1) scan for nearby items
; 2) move to item and grab
; 3) carry item to a drop zone near bottom-right corner
; 4) drop, then continue searching (random walk if no item is found in scan range)
;
; Assemble:
;   64tass --flat -o robot_scavenger.bin examples/robot_scavenger.asm
;
; MMIO used:
;   $FF00 move direction
;   $FF01 command (bit0 move, bit1 grab, bit2 drop)
;   $FF10/$FF11 X lo/hi
;   $FF12/$FF13 Y lo/hi
;   $FF14 carrying
;   $FF15 item_here
;   $FF24/$FF25 random bytes (for pseudo-random movement)
;   $FF30 scan control, $FF31 scan status, $FF32 scan range, $FF33 scan latency
; Scan results:
;   $FE00 = count
;   $FE01... = [id][rel_x][rel_y][param] entries

* = $8000

; Zero-page state
found_item = $0010
target_dx  = $0011
target_dy  = $0012
tmp_count  = $0013
tmp_ptr_lo = $0014
tmp_ptr_hi = $0015
tmp_id     = $0016
stuck_ctr  = $0017
escape_ctr = $0018

; Constants
ITEM_ID        = $02
DIR_UP         = $01
DIR_RIGHT      = $02
DIR_DOWN       = $03
DIR_LEFT       = $04
DROP_TARGET_X  = 46
DROP_TARGET_Y  = 30

start:
    lda #$07
    sta $FF32               ; scan range 7x7
    lda #$0A
    sta $FF33               ; scan latency 10 instructions
    lda #$00
    sta found_item
    sta stuck_ctr
    sta escape_ctr
    FUCK

main_loop:
    lda $FF14               ; carrying?
    bne carrying_flow

    jsr scan_for_item
    lda found_item
    beq no_item_visible

    jsr move_towards_rel_target
    lda $FF15               ; item here?
    beq main_loop
    jsr cmd_grab
    jmp main_loop

no_item_visible:
    jsr random_step
    jmp main_loop

carrying_flow:
    lda escape_ctr
    beq carrying_normal
    lda #DIR_LEFT
    jsr cmd_move_a
    dec escape_ctr
    jmp main_loop

carrying_normal:
    jsr move_to_drop_zone
    lda $FF02
    and #$05               ; move/drop failed bits
    beq carry_progress_ok
    inc stuck_ctr
    lda stuck_ctr
    cmp #$06
    bcc main_loop
    lda #$04
    jsr cmd_drop           ; release and recover from corner jam
    lda #$06
    sta escape_ctr
    lda #$00
    sta stuck_ctr
    jmp main_loop

carry_progress_ok:
    lda #$00
    sta stuck_ctr
    jmp main_loop

; ---------- scanner ----------

scan_for_item:
    lda #$00
    sta found_item
    lda #$00
    sta target_dx
    sta target_dy

    lda #$01
    sta $FF30               ; start scan (one-shot)

wait_scan_busy:
    lda $FF31
    and #$01                ; busy bit
    bne wait_scan_busy

    lda $FE00
    sta tmp_count
    beq scan_done

    lda #$01
    sta tmp_ptr_lo
    lda #$FE
    sta tmp_ptr_hi

scan_loop:
    ldy #$00
    lda (tmp_ptr_lo),y
    sta tmp_id
    cmp #ITEM_ID
    bne scan_next

    iny
    lda (tmp_ptr_lo),y
    sta target_dx
    iny
    lda (tmp_ptr_lo),y
    sta target_dy
    lda #$01
    sta found_item
    rts

scan_next:
    clc
    lda tmp_ptr_lo
    adc #$04
    sta tmp_ptr_lo
    bcc scan_ptr_ok
    inc tmp_ptr_hi
scan_ptr_ok:
    dec tmp_count
    bne scan_loop

scan_done:
    rts

; ---------- movement/commands ----------

move_towards_rel_target:
    lda target_dx
    beq rel_y_axis
    bmi rel_move_left
    lda #DIR_RIGHT
    jmp cmd_move_a
rel_move_left:
    lda #DIR_LEFT
    jmp cmd_move_a

rel_y_axis:
    lda target_dy
    beq rel_noop
    bmi rel_move_up
    lda #DIR_DOWN
    jmp cmd_move_a
rel_move_up:
    lda #DIR_UP
    jmp cmd_move_a

rel_noop:
    rts

move_to_drop_zone:
    lda $FF10               ; x lo
    cmp #DROP_TARGET_X
    beq drop_x_ok
    bcc drop_move_right
    lda #DIR_LEFT
    jmp cmd_move_a
drop_move_right:
    lda #DIR_RIGHT
    jmp cmd_move_a

drop_x_ok:
    lda $FF12               ; y lo
    cmp #DROP_TARGET_Y
    beq at_drop_zone
    bcc drop_move_down
    lda #DIR_UP
    jmp cmd_move_a
drop_move_down:
    lda #DIR_DOWN
    jmp cmd_move_a

at_drop_zone:
    lda #$04
    jsr cmd_drop
    rts

random_step:
    lda $FF24
    eor $FF25
    and #$03
    clc
    adc #$01                ; map 0..3 -> 1..4
    jsr cmd_move_a
    rts

cmd_move_a:
    sta $FF00
    lda #$01
    sta $FF01
wait_move_done:
    lda $FF01
    and #$01
    bne wait_move_done
    rts

cmd_grab:
    lda #$02
    sta $FF01
wait_grab_done:
    lda $FF01
    and #$02
    bne wait_grab_done
    rts

cmd_drop:
    sta $FF01
wait_drop_done:
    lda $FF01
    and #$04
    bne wait_drop_done
    rts
