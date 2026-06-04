; Minimal startup entry for freestanding robot C programs.
; Provides __STARTUP__ expected by our linker config and jumps to _main.
;
; CRITICAL: Initialize c_sp (C stack pointer) before _main. cc65 runtime uses
; c_sp for stack-relative stores (STA (c_sp),Y). If uninitialized (0), decsp2
; yields c_sp=0xFFFE,0xFFFC,...0xFFF2, and STA (c_sp),Y corrupts MMIO at
; 0xFFF2/0xFFF3 (LV threshold) and 0xFFFE/0xFFFF (BRK vector).

        .import _main
        .importzp c_sp
        .export __STARTUP__

        .segment "STARTUP"
__STARTUP__:
        ; c_sp = top of C stack. RAM is 0x8000..0xFDFF; stack grows down from 0xFDFF.
        lda #$FF
        sta c_sp
        lda #$FD
        sta c_sp+1
        jmp _main
