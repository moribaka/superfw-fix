// Diablo v0.9.7.8，区段名为游戏 ROM 偏移。共用 v0.9.4 的 .blank 区段。
// 保留日志头、提交次序及校验。只改两组 SRAM 的选择与读写。
.syntax unified
.cpu arm7tdmi
.thumb
.section .p65302,"ax"
  b 0x08065316
.section .p65324,"ax"
  bl read_select_bank
.section .p6533a,"ax"
  movs r0,#1
  movs r2,#0
  b 0x0806534a
.section .p6534a,"ax"
  bl read_reset_bank
.section .p65368,"ax"
  b 0x0806537c
.section .p65380,"ax"
  bl first_bank
.section .p653a2,"ax"
  b 0x080653b0
.section .p653b0,"ax"
  bl second_bank

// 使用游戏已有的受支持器件标识，保留长度与日志状态字。
.section .p6546c,"ax"
  ldr r5,[sp,#68]
  ldr r2,=0x1362
  ldr r3,=0x02001504
  str r2,[r3]
  b 0x080654c0
  .ltorg
.section .p654fc,"ax"
  ldr r0,[sp,#88]
  bl select_r3
  b 0x08065510
.section .p6553c,"ax"
  b 0x0806554e
.section .p65560,"ax"
  bl select_r1

// 当前 bank 内按游戏原来的 4 KiB 扇区范围擦除。
.section .p6557e,"ax"
  ldr r5,[sp,#68]
  ldr r1,[sp,#88]
  ldr r2,[sp,#48]
  ldr r3,[sp,#44]
  subs r3,#1
  adds r2,r2,r3
  bics r2,r3
  movs r3,#255
1:
  strb r3,[r1,r0]
  adds r0,#1
  cmp r0,r2
  blo 1b
  b 0x080655b0
.section .p6564c,"ax"
  ldr r0,[sp,#16]
  bl select_r0
  b 0x08065662
.section .p656ca,"ax"
  ldr r0,[sp,#20]
  bl select_r0
  b 0x080656e0
.section .p65750,"ax"
  ldr r0,[sp,#84]
  bl select_r0
  b 0x08065766

// 利用原字节编程函数本体容纳分 bank 调用，保留调用现场。
.section .p65918,"ax"
  movs r2,#7
  lsls r2,r2,#25
  strb r1,[r2,r0]
  movs r0,#1
  bx lr
.thumb_func
first_bank:
  movs r4,#0
  b select_r4
.thumb_func
second_bank:
  movs r4,#1
select_r4:
  push {r0-r3,lr}
  movs r0,r4
  b switch_bank
.thumb_func
select_r0:
  push {r0-r3,lr}
  b switch_bank
.thumb_func
select_r1:
  push {r0-r3,lr}
  movs r0,r1
  b switch_bank
.thumb_func
select_r3:
  push {r0-r3,lr}
  movs r0,r3
switch_bank:
  bl bank_select
  pop {r0-r3}
  pop {pc}
