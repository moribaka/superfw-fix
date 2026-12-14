.arm
.align 2
xip_prepare_iwram:
  push {r4-r8,lr}
  adr r0,xip_copy_bridge
  ldr r1,=0x03001d00
  mov r2,r1
  mov r3,#(xip_copy_bridge_end-xip_copy_bridge)/4
1:
  ldr r4,[r0],#4
  str r4,[r1],#4
  subs r3,r3,#1
  bne 1b
  mov lr,pc
  bx r2
  pop {r4-r8,pc}
.pool

// IWRAM 已暂存。通过这段内存代码从固件 NOR 装入映射辅助例程。
xip_copy_bridge:
  ldr r6,=0x04000204
  ldrh r7,[r6]
  mov r0,#0x4000
  strh r0,[r6]
  ldr r4,=0x09fffffe
  ldr r5,=0xa55a
  mov r0,#0x100
  mov r8,#8
1:
  strh r5,[r4]
  strh r5,[r4]
  strh r0,[r4]
  subs r8,r8,#1
  bne 1b
  strh r5,[r4]
  strh r5,[r4]
  strh r8,[r4]
  strh r8,[r4]
  ldr r0,=__IGM_IWRAM_LOAD__
  ldr r1,=0x03000000
  ldr r2,=__IGM_IWRAM_CODE_BYTES__
2:
  ldr r3,[r0],#4
  str r3,[r1],#4
  subs r2,r2,#4
  bne 2b
  strh r5,[r4]
  strh r5,[r4]
  mov r0,#5
  strh r0,[r4]
  strh r0,[r4]
  strh r7,[r6]
  bx lr
.pool
xip_copy_bridge_end:

xip_enter:
  push {r0,r1,lr}
  ldr r2,=xip_sob
  ldr r3,sob_addr
  str r3,[r2]
  ldr r2,=spill_addr
  ldr r3,game_spill_addr
  str r3,[r2]
  ldr r2,=spill_header_addr
  ldr r3,game_spill_header_addr
  str r3,[r2]
  ldr r2,=native_irq_cpsr
  ldr r3,game_native_irq_cpsr
  str r3,[r2]
  ldr r2,=xip_running_on_nor
  ldr r3,running_on_nor
  str r3,[r2]
  ldr r2,=xip_game_map
  ldr r3,game_nor_map
  str r3,[r2]
  ldr r3,game_nor_map+4
  str r3,[r2,#4]
  pop {r0,r1,lr}
  ldr r2,=xip_enter_ram
  bx r2
.pool
.global game_nor_map
game_nor_map: .space 8

.section .text,"ax",%progbits
.arm
def_function(sc_issdhc):
  ldr r0,=drv_issdhc
  ldr r0,[r0]
  bx lr
def_function(sc_rca):
  ldr r0,=drv_rca
  ldr r0,[r0]
  bx lr
.pool
.section .iwram.text,"ax",%progbits
.arm
.align 2
xip_enter_ram:
  push {r4-r8,lr}
  mov r4,r0
  mov r5,r1
  ldr r6,=0x04000204
  ldrh r7,[r6]
  mov r0,#0x4000
  strh r0,[r6]
  mov r0,#0
  bl xip_set_mode
  mov r0,r4
  mov lr,pc
  bx r5
  mov r0,#5
  bl xip_set_mode
  ldr r0,xip_running_on_nor
  cmp r0,#0
  beq 3f
  bl xip_restore_nor_map
3:
  ldr r0,native_irq_cpsr
  ldr r1,xip_sob
  ldr r2,xip_irq_offset
  str r0,[r1,r2]
  strh r7,[r6]
  pop {r4-r8,pc}
xip_irq_offset:
  .word game_native_irq_cpsr-ingame_menu

xip_restore_nor_map:
  push {r4,r5,lr}
  adr r4,xip_game_map
  mov r5,#8
1:
  ldrb r0,[r4],#1
  orr r0,r0,#0x100
  bl xip_set_mode
  subs r5,r5,#1
  bne 1b
  pop {r4,r5,pc}

def_function(xip_set_mode):
  cmp r0,#0x100
  strlo r0,xip_mode
  mov r1,#0x0a000000
  ldr r2,=0xa55a
  strh r2,[r1,#-2]
  strh r2,[r1,#-2]
  strh r0,[r1,#-2]
  strh r0,[r1,#-2]
  bx lr

// 访问现场暂存区期间只运行内部 RAM 及 SDRAM 中的原版复制例程。
.macro mapped_callback name
def_function(\name):
  push {r0-r5,ip,lr}
  ldr r5,xip_mode
  mov r0,#5
  bl xip_set_mode
  ldr r4,xip_sob
  ldr ip,.Lcallback_offset\@
  add ip,ip,r4
  ldmia sp,{r0-r3}
  mov lr,pc
  bx ip
  mov r0,r5
  bl xip_set_mode
  pop {r0-r5,ip,lr}
  bx lr
.Lcallback_offset\@:
  .word game_\name-ingame_menu
.endm
mapped_callback scatter_read
mapped_callback scatter_write
mapped_callback scatter_restore_borrowed

// 只切换总线映射。即时存档格式及写入、还原顺序由原菜单负责。
def_function(xip_rom_copy):
  push {r4-r8,lr}
  mov r4,r0
  mov r5,r1
  mov r6,r2
  ldr r8,xip_mode
  mov r0,#5
  bl xip_set_mode
  orr r0,r4,r5
  orr r0,r0,r6
  tst r0,#3
  bne 2f
1:
  ldr r7,[r5],#4
  str r7,[r4],#4
  subs r6,r6,#4
  bne 1b
  b 3f
2:
  ldrh r7,[r5],#2
  strh r7,[r4],#2
  subs r6,r6,#2
  bne 2b
3:
  mov r0,r8
  bl xip_set_mode
  pop {r4-r8,lr}
  bx lr

.global spill_addr,spill_header_addr,native_irq_cpsr
spill_addr: .word 0
spill_header_addr: .word 0
native_irq_cpsr: .word 0
xip_running_on_nor: .word 0
xip_sob: .word 0
.global xip_game_map
xip_game_map: .space 8
.pool

.global xip_mode
xip_mode: .word 0

// IRQ 入口保留独立的 System 栈。System 回调使用原有的活动栈恢复路径。
def_function(snapshot_store_system_bank):
  mrs r1,cpsr
  and r1,r1,#31
  cmp r1,#0x12
  bxne lr
  ldr r1,=0x31535953             // SYS1，使用寄存器块原有的保留空间
  str r1,[r0],#4
  stmia r0,{sp,lr}^
  nop
  bx lr

def_function(snapshot_load_system_bank):
  ldr r1,[r0],#4
  ldr r2,=0x31535953
  cmp r1,r2
  bxne lr                        // 旧即时档没有该字段
  mrs r1,cpsr
  and r1,r1,#31
  cmp r1,#0x12
  bxne lr
  ldmia r0,{sp,lr}^
  nop
  bx lr
  .pool
