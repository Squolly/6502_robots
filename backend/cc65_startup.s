; Minimal startup entry for freestanding robot C programs.
; Provides __STARTUP__ expected by our linker config and jumps to _main.

        .import _main
        .export __STARTUP__

        .segment "STARTUP"
__STARTUP__:
        jmp _main
