/*
 * Copyright (C) 2024 David Guillen Fandos <david@davidgf.net>
 *
 * This program is free software: you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.	 See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see
 * <http://www.gnu.org/licenses/>.
 */

#define BOOTNDS_SP9_SVC  0x023FFD80     /* From 0x023FFD00 to 0x023FFD80 */
#define BOOTNDS_SP9_IRQ  0x023FFD00     /* From 0x023FFC80 to 0x023FFD00 */
#define BOOTNDS_SP9_SYS  0x023FFC80     /* From 0x023FFC00 to 0x023FFC80 */

#define REG_WRAMCNT      0x04000247
#define REG_EXMEMCNT     0x04000204

#define REG_DISPCNT_A    0x04000000
#define REG_DISPCNT_B    0x04001000
#define REG_IPCSYNC      0x04000180
#define REG_IME          0x04000208
#define REG_MEMCTRL      0x04000800
#define REG_VRAMCNT_CD   0x04000242

#define START_ARM_FUNC(name)  \
  .arm;                       \
  .global name;               \
  .type name, %function;      \
  .balign 4;                  \
  name:

#define START_THUMB_FUNC(name)\
  .thumb;                     \
  .balign 4;                  \
  .global name;               \
  .thumb_func;                \
  .type name, %function;      \
  name:


.section .text

// Writes the LR register for CPU undef mode (RTC register)
START_THUMB_FUNC(set_undef_lrsp)
  mov r2, pc; bx r2    // Go into arm mode
  .arm

  mrs r2, CPSR         // Save the current CPSR
  msr CPSR_c, $0x9B    // Move to undefined mode
  mov lr, r0           // Store in UNDEF[LR]
  mov sp, r1           // Store in UNDEF[SP]
  ldr r3, =0xD00000DF
  msr SPSR, r3
  msr CPSR_c, r2       // Restore original model and CPSR
  bx lr

START_THUMB_FUNC(get_undef_lr)
  bx pc
  nop
  .arm
  mrs r1, CPSR
  msr CPSR_c, $0x9B
  mov r0, lr
  msr CPSR_c, r1
  bx lr

START_THUMB_FUNC(get_undef_sp)
  bx pc
  nop
  .arm
  mrs r1, CPSR
  msr CPSR_c, $0x9B
  mov r0, sp
  msr CPSR_c, r1
  bx lr

START_THUMB_FUNC(get_undef_signature)
  bx pc
  nop
  .arm
  mrs r1, CPSR
  msr CPSR_c, $0x9B
  mrs r0, SPSR
  msr CPSR_c, r1
  bx lr

// Writes the LR register for CPU abort mode (IGM-KeyCombo register)
START_THUMB_FUNC(set_abort_lr)
  mov r2, pc; bx r2    // Go into arm mode
  .arm

  mrs r2, CPSR         // Save the current CPSR
  msr CPSR_c, $0x97    // Move to abort mode
  mov lr, r0           // Store in ABORT[LR]
  mov sp, r1           // Initial cheat state for the NOR startup trampoline.
  msr CPSR_c, r2       // Restore original model and CPSR
  bx lr

#ifdef SUPPORT_NORGAMES
// Performs a quick check on a buffer for 0xFF values (aligned in 32 byte blocks)
START_THUMB_FUNC(check_erased_32xff)
  push {r4, r5, r6}

1:
  ldmia r0!, {r2, r3, r4, r5}
  and r2, r3
  and r4, r5
  and r2, r4
  ldmia r0!, {r3, r4, r5, r6}
  and r3, r4
  and r5, r6
  and r3, r5
  and r2, r3
  add r2, $1
  bne 2f
  sub r1, $1
  bne 1b

  pop {r4, r5, r6}
  mov r0, $1
  bx lr
2:
  pop {r4, r5, r6}
  mov r0, $0
  bx lr
#endif

#define WAIT_SYNC(value, wcnt)  \
  1:                            \
    ldr r0, =(wcnt);            \
    swi 0x30000;                \
                                \
    ldr r0, =REG_IPCSYNC;       \
    ldr r1, [r0];               \
    and r1, $0xF;               \
    cmp r1, $(value);           \
    bne 1b

#define SET_SYNC(value)         \
  ldr r0, =REG_IPCSYNC;         \
  mov r1, $(value << 8);        \
  str r1, [r0];

// This code starts an already loaded NDS rom. The memory map at this point:
// Main RAM:
//  - [0x02000000, 0x023BFE00)   - Loaded ARM9 payload
//  - [0x023C0000, 0x023FEC00)   - Current superFW ewram payload (this code, 251KiB)
//  - [0x023FEC00, 0x023FF800)   - Bootloader reloc mirror (max 3KiB)
//  - [0x023FF800, 0x023FFD80)   - ARM9 stack (only during boot, ~1.4KiB bytes, SVC+IRQ+SYS stacks)
//  - [0x023FFD80, 0x023FFE00)   - ARM7 stack (in bootloader, max 128 bytes)
//  - [0x023FFE00, 0x02400000)   - NDS header (already loaded)
START_THUMB_FUNC(nds_launch)
  mov r2, pc; bx r2            // Go into arm mode
  .arm

  // Setup IRQ, SVC and System stack pointers, we are about to remap.
  // No return to the menu firmware beyond this point.
  msr cpsr, #0x13          @ SVC Mode
  ldr sp, =(BOOTNDS_SP9_SVC)
  msr cpsr, #0x12          @ IRQ Mode
  ldr sp, =(BOOTNDS_SP9_IRQ)
  msr cpsr, #0x1F          @ System Mode
  ldr sp, =(BOOTNDS_SP9_SYS)

  // Remap the shared WRAM to ARM7, this is the default mapping it seems.
  ldr r0, =REG_WRAMCNT
  mov r1, $0x3
  strb r1, [r0]

  // Also remap the VRAM-D as WRAM/VRAM, it's used as tmp storage for the ARM7 payload
  ldr r0, =REG_VRAMCNT_CD
  mov r1, $0x8200
  strh r1, [r0]

  // Signal the ARM7 that we are about to launch/reset.
  SET_SYNC(0x5)

  WAIT_SYNC(0x6, 512)   // Wait until the ARM7 responds

  SET_SYNC(0x7)         // Request get-ready (ie. copy data if needed)

  // Wait until the ARM7 is done copying and is ready to reset.
  WAIT_SYNC(0xF, 512)

  // The ARM7 finished copying any data, we disable VRAM_D
  ldr r0, =REG_VRAMCNT_CD
  mov r1, $0
  strh r1, [r0]

  // The ARM7 is ready, and waiting for reset signal.
  // Initialize any state to a well known-state for the NDS rom.

  mov r1, $0x80                 // Disable displays
  ldr r0, =REG_DISPCNT_A
  str r1, [r0]
  ldr r0, =REG_DISPCNT_B
  str r1, [r0]

  // Default value (or sensible?)
  ldr r0, =REG_EXMEMCNT
  ldr r1, =0xE880
  str r1, [r0]

  // TODO: Wait for vcount exactly zero on the edge?
  // while(REG_VCOUNT!=191);
  // while(REG_VCOUNT==191);

  // TODO: What else does require initialization?

  // Signal the ARM7 to go reset/launch now!
  SET_SYNC(0xF)

  // Wait a bit, ensure the ARM7 receives it (in case the .NDS clears IPCSYNC)
  mov r0, $(16*1024)
  swi 0x30000

  // Go reset the ARM9 as well! The payload should be properly loaded and ready
  swi 0x0

.pool


.section .ewram
.balign 4
ewram_test_zone:
  .word 0x0, 0x0, 0x0, 0x0


.section .iwram.text, "ax", %progbits
.balign 4

#ifdef SUPERCHIS_IO
// 相邻两列共用一次 VRAM 半字读写。奇数起点和末尾单列分别处理。
START_ARM_FUNC(xmb_blit_columns)
  push {r4-r11}
  ldr r9, [sp, #32]
  orr r10, r3, r3, lsl #8
  mov ip, #0x100
  add ip, ip, #1
1:
  ldrh r4, [r1], #2
  cmp r2, #1
  beq 4f
  tst r0, #1
  bne 4f
  ldrh r5, [r1], #2
  // 每列取八行放入低、高字节。上半部和下半部共用绘制循环。
  and r6, r4, #0xff
  orr r6, r6, r5, lsl #8
  mov r7, r0
  bic r5, r5, #0xff
  orr r5, r5, r4, lsr #8
3:
  .irp bit,0,1,2,3,4,5,6,7
    .if \bit == 0
      ands r8, ip, r6
    .else
      ands r8, ip, r6, lsr #\bit
    .endif
    // 将两个点分别展开为字节掩码，只替换着色像素。
    rsbne r8, r8, r8, lsl #8
    ldrneh r11, [r7]
    eorne r11, r11, r10
    bicne r11, r11, r8
    eorne r11, r11, r10
    strneh r11, [r7]
    add r7, r7, r9
  .endr
  movs r6, r5
  mov r5, #0
  bne 3b
  add r0, r0, #2
  subs r2, r2, #2
  bne 1b
  b 5f
4:
  tst r0, #1
  moveq r5, #0xff00
  movne r5, #0xff
  moveq r6, r3
  movne r6, r3, lsl #8
  bic r7, r0, #1
2:
  .rept 4
    movs r4, r4, lsr #1
    ldrcsh r8, [r7]
    andcs r8, r8, r5
    orrcs r8, r8, r6
    strcsh r8, [r7]
    add r7, r7, r9
  .endr
  cmp r4, #0
  bne 2b
  add r0, r0, #1
  subs r2, r2, #1
  bne 1b
5:
  pop {r4-r11}
  bx lr

// r2 是连续的 32 字节块数，播放音效时由 CPU 搬运。
START_ARM_FUNC(xmb_copy_background)
  push {r4-r10}
1:
  ldmia r1!, {r3-r10}
  stmia r0!, {r3-r10}
  subs r2, r2, #1
  bne 1b
  pop {r4-r10}
  bx lr

// 每个半字索引对应一个图块，每个图块横向覆盖 16 像素。
START_ARM_FUNC(orbit_camera_rows)
  push {r4-r8}
1:
  ldrh r4, [r1], #2
  add r4, r2, r4, lsl #4
  ldmia r4, {r5-r8}
  stmia r0!, {r5-r8}
  subs r3, r3, #1
  bne 1b
  pop {r4-r8}
  bx lr
#endif

// Slower copy to ROM routine. Performs checks on the written data.
START_ARM_FUNC(rom_copy_write16)
  push {r4-r11}

  // Copy using non-SEQ accesses.
1:
  ldmia r1!, {r4-r11}

  strh r4, [r0], #2
  lsr r4, #16
  strh r4, [r0], #2

  strh r5, [r0], #2
  lsr r5, #16
  strh r5, [r0], #2

  strh r6, [r0], #2
  lsr r6, #16
  strh r6, [r0], #2

  strh r7, [r0], #2
  lsr r7, #16
  strh r7, [r0], #2

  strh r8, [r0], #2
  lsr r8, #16
  strh r8, [r0], #2

  strh r9, [r0], #2
  lsr r9, #16
  strh r9, [r0], #2

  strh r10, [r0], #2
  lsr r10, #16
  strh r10, [r0], #2

  strh r11, [r0], #2
  lsr r11, #16
  strh r11, [r0], #2

  subs r2, $32
  bhi 1b

  pop {r4-r11}
  bx lr


START_ARM_FUNC(test_fast_ewram)
  push {r4-r9}

  // Test EWRAM reads/writes when overclocked
  ldr r1, =REG_MEMCTRL
  ldr r2, =ewram_test_zone

  ldr r0, =0x0E000020          // EWRAM enabled and 1 wait state
  str r0, [r1]

  adr r0, .dummy_data
  ldm r0, {r0, r3, r4, r5}

  stm r2, {r0, r3, r4, r5}     // Write data to EWRAM
  nop; nop; nop;
  ldm r2, {r6, r7, r8, r9}     // Read the data back

  cmp r0, r6
  cmpeq r3, r7
  cmpeq r4, r8
  cmpeq r5, r9
  moveq r0, $1                // r0 is one if the tests passed
  movne r0, $0

  ldr r2, =0x0D000020         // Go back to two wait states
  str r2, [r1]

  pop {r4-r9}
  bx lr

.dummy_data:
  .word 0xDEADBEEF, 0x0BADC0DE, 0xABAD1DEA, 0xDAB1D6F0


START_ARM_FUNC(launch_reset)
  // Check arg[1], if non-zero, overclock EWRAM
  cmp r1, $0
  ldr r1, =REG_MEMCTRL
  ldrne r2, =0x0E000020
  ldreq r2, =0x0D000020
  str r2, [r1]

  // Check arg[0], if set, do a hard_reset
  cmp r0, $0
  bne hard_reset

  // fallback to soft_reset

soft_reset:
  ldr r0, =0x03007FFA
  mov r1, $0
  strb r1, [r0]            // Reset flag clear (means reset to ROM)
  ldr r0, =REG_IME
  strb r1, [r0]            // Disable interrupts

  // Reset stack values
  mov r0, #0xD3
  msr cpsr_cf, r0
  ldr sp, =0x03007FE0    // Default SVC BIOS mode stack value

  mov r0, #0x92
  msr cpsr_cf, r0
  ldr sp, =0x03007FA0    // Default IRQ BIOS mode stack value

  mov r0, #0x9F
  msr cpsr_cf, r0        // Restore system mode.
  ldr sp, =0x03007F00    // Default BIOS value

  ldr r7, =0x04000204
  ldr r8, [r7]           // Preserve WAITCNT

  // Copy the final clear + reset routine to the safe area
  ldr r0, =0x03007E00
  adr r1, 1f

  ldmia r1, {r2-r5}
  stmia r0, {r2-r5}

  bx r0

  .pool

  // Clears IWRAM (but the last 200 bytes of IWRAM)
  // and performs the soft reset.
  // Preserves WAITCNT while doing so!
1:
  mov r0, $0xFF
  swi 0x010000     // Clear all memory! Also I/O memory :D
  str r8, [r7]     // Restore WAITCNT
  swi 0x000000

hard_reset:
  ldr r0, =REG_IME         // Disable interrupts
  mov r1, $0
  strh r1, [r0]

  swi 0x260000             // Resets through the BIOS opening animation


START_THUMB_FUNC(running_on_nds)
  // Overwrites a couple of words in RAM and checks whether they are mirrored
  // (would mean GBA) or not (it must be an NDS with more memory).
  // Restores the data to its previous state before returning.
  push {r4, r5}
  ldr r0, =0x02000000
  ldr r1, =(0x02000000 + 256*1024)
  ldr r2, =0xDEADBEEF
  ldr r3, =0x600DF00D

  ldr r4, [r0]     // Backup data
  ldr r5, [r1]

  str r2, [r0]     // Write two funny values
  str r3, [r1]

  ldr r2, [r0]     // Read the values back
  ldr r3, [r1]

  str r4, [r0]     // Restore original values
  str r5, [r1]

  mov r0, $0       // Assuming GBA for now
  cmp r2, r3
  beq 1f           // Equal means GBA, so return zero.
  mov r0, $1       // Return one if values are different (NDS)

1:
  pop {r4, r5}
  bx lr


// It should be fine for NDS since it runs from WRAM and it has 4 cycles/access.
START_ARM_FUNC(wait_ms)
  mov r1, $2096    // 2^24 cycles / 1000 / 8
  mul r0, r1, r0
1:
  nop; nop
  nop; nop
  subs r0, $1
  bne 1b
  bx lr

START_ARM_FUNC(set_irq_enable)
  cmp r0, $0
  mrs r1, cpsr
  bicne r1, #0x80   // IRQ bit is number 7
  orreq r1, #0x80   // Represents "Disable IRQ" bit
  msr cpsr, r1
  bx lr

START_ARM_FUNC(gba_irq_handler)
  ldr r0, =irq_handler_fn
  bx r0

.pool

#include "upkrunpack16.S"

