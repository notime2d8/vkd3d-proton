        .text
        .globl "#nothing"
        .def "#nothing"; .scl 2; .type 32; .endef
        .p2align 2
"#nothing":
        ret

        .section .rdata,"dr"
        .globl _load_config_used
        .p2align 3
_load_config_used:
        .word 0x140
        .fill 0xc4,1,0
        .xword __chpe_metadata
        .fill 0x70,1,0

        .p2align 3
__chpe_metadata:
        .word 1
        .rva __hybrid_code_map
        .word __hybrid_code_map_count
        .rva __x64_code_ranges_to_entry_points
        .rva __arm64x_redirection_metadata
        .rva __os_arm64x_dispatch_call_no_redirect
        .rva __os_arm64x_dispatch_ret
        .rva __os_arm64x_check_call
        .rva __os_arm64x_check_icall
        .rva __os_arm64x_check_icall_cfg
        .word 0
        .word 0
        .word __x64_code_ranges_to_entry_points_count
        .word __arm64x_redirection_metadata_count
        .rva __os_arm64x_get_x64_information
        .rva __os_arm64x_set_x64_information
        .rva __arm64x_extra_rfe_table
        .word __arm64x_extra_rfe_table_size
        .rva __os_arm64x_x64_jump
        .rva __os_arm64x_helper3
        .rva __os_arm64x_helper4
        .rva __os_arm64x_helper5
        .rva __os_arm64x_helper6
        .rva __os_arm64x_helper7
        .rva __os_arm64x_helper8

        .section .data,"dw"
        .p2align 3
__os_arm64x_dispatch_call_no_redirect:
        .xword 0
__os_arm64x_dispatch_ret:
        .xword 0
__os_arm64x_check_call:
        .xword 0
__os_arm64x_check_icall:
        .xword 0
__os_arm64x_check_icall_cfg:
        .xword 0
__os_arm64x_get_x64_information:
        .xword 0
__os_arm64x_set_x64_information:
        .xword 0
__os_arm64x_x64_jump:
        .xword 0
__os_arm64x_helper3:
        .xword 0
__os_arm64x_helper4:
        .xword 0
__os_arm64x_helper5:
        .xword 0
__os_arm64x_helper6:
        .xword 0
__os_arm64x_helper7:
        .xword 0
__os_arm64x_helper8:
        .xword 0
