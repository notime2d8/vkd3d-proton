        // Windows loads no file without code (ERROR_BAD_EXE_FORMAT)
        .text
        .globl nothing
        .p2align 2
nothing:
        ret

        .section .rdata,"dr"
        .globl _load_config_used
        .p2align 3
_load_config_used:
        .word 0x140
        .fill 0x13c,1,0
