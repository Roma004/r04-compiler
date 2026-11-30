SECTIONS
{
    __vm_mem_start = .;

    .vm.data : ALIGN(64) {
        *(.vm.data)
        *(.vm.data.*)
    }

    __vm_text_start = .;
    .vm.text : ALIGN(64) {
        KEEP(*(.vm.text))
        *(.vm.text.*)
    }
    __vm_text_end = .;

    __vm_stack_start = .;
    .vm.stack (NOLOAD) : ALIGN(16) {
        . += 0x10000;
    }
    __vm_stack_end = .;

    __vm_mem_end = .;
}
INSERT AFTER .data;