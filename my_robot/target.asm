* = $8000

target_x = $5000 
target_y = $5001 

UP          = #1
RIGHT       = #2
DOWN        = #3
LEFT        = #4

pos_x = $ff10 
pos_y = $ff12 

dir = $ff00 
cmd = $ff01 
scan_range = $ff32 
scan_cmd = $ff30 

MOVE = #1

main: 
    lda #44
    sta target_x 
    lda #26
    sta target_y  
    jsr target 

    lda #5 
    sta scan_range 
    lda #1
    sta scan_cmd 
    jmp main 

target: 
check_x: 
    lda pos_x 
    cmp target_x 
    bcc lower_x  
    beq check_y

; larger x 
    lda LEFT 
    sta dir 
    lda MOVE 
    sta cmd 
    rts 

lower_x: 
    lda RIGHT 
    sta dir 
    lda MOVE 
    sta cmd 
    rts 

check_y 
    lda pos_y 
    cmp target_y 
    bcc lower_y 
    beq done_target

; larger y
    lda UP 
    sta dir 
    lda MOVE 
    sta cmd 
    rts 

lower_y: 
    lda DOWN 
    sta dir 
    lda MOVE 
    sta cmd 
    rts 

done_target: 
    rts
    