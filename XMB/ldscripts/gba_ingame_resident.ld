/* 菜单正文只在固件区取指。初始数据和模式切换代码按原入口装入工作内存。 */
OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(ingame_menu)

MEMORY {
    FLASH : ORIGIN = IGM_FLASH_BASE, LENGTH = 64K
    EWRAM : ORIGIN = 0x02000000, LENGTH = 16K
    IWRAM : ORIGIN = 0x03000000, LENGTH = 5K
}

SECTIONS {
    .ingame_menu_start : ALIGN(4) {
        __BINARY_START__ = .;
        KEEP (*(.ingame_menu_start))
        . = ALIGN(32);
    } > EWRAM

    .text : ALIGN(4) { *(.text .text.* .iwram_code .gnu.linkonce.t.*) } > FLASH
    .rodata : ALIGN(4) { *(.rodata .rodata.*) . = ALIGN(4); } > FLASH

    .iwram : ALIGN(4) {
        __IWRAM_START__ = .;
        *(.iwram .iwram.*)
        *iwram.*(.text*)
        . = ALIGN(4);
    } > IWRAM AT > FLASH

    .data : ALIGN(4) {
        __DATAS_START__ = .;
        *iwram.*(.data*)
        *(.data .data.* .bss .bss.*)
        . = ALIGN(32);
        __DATAS_END__ = .;
        __IWRAM_END__ = .;
    } > IWRAM AT > EWRAM

    __IGM_DATA_OFFSET__ = LOADADDR(.data) - __BINARY_START__;
    __IGM_IWRAM_LOAD__ = LOADADDR(.iwram);
    __IGM_IWRAM_CODE_BYTES__ = SIZEOF(.iwram);
    __BINARY_SIZE__ = LOADADDR(.data) + SIZEOF(.data) - __BINARY_START__;
    __EWRAM_SIZE__ = 1024;
    __IWRAM_SIZE__ = __IWRAM_END__ - __IWRAM_START__;
}

ASSERT(ingame_menu == 0x02000000, "Menu entry header moved")
ASSERT(irq_boot_hooks == 0x02000400, "IRQ boot hooks moved")
ASSERT(scatter_nor_entry == 0x0200113c, "Installed NOR entry moved")
ASSERT(scatter_nor_cheats == 0x0200114c, "Installed NOR cheat entry moved")
