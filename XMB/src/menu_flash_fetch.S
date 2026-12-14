// 游戏现场已由原入口保存。取完正文后接回原 IWRAM 初始化。
.syntax unified
.cpu arm7tdmi
.arm
.text
.global fetch_start, fetch_config
fetch_start:
    adr r0,flash_copy
    ldr r1,=0x03001000
    mov r3,r1
    mov r2,#(flash_copy_end-flash_copy)
1:  ldr r12,[r0],#4
    str r12,[r1],#4
    subs r2,r2,#4
    bne 1b
    bx r3
    .ltorg
flash_copy:
    ldr r6,waitcnt
    ldrh r10,[r6]
    mov r3,#0x4000
    strh r3,[r6]
    ldr r8,port
    ldr r9,magic
    mov r7,#8
    mov r3,#0x100
2:  strh r9,[r8]
    strh r9,[r8]
    strh r3,[r8]
    subs r7,r7,#1
    bne 2b
    mov r3,#0
    strh r9,[r8]
    strh r9,[r8]
    strh r3,[r8]
    strh r3,[r8]
    adr r0,fetch_config
    ldmia r0,{r0,r2}
    ldr r1,ewram_body
3:  ldr r3,[r0],#4
    str r3,[r1],#4
    subs r2,r2,#4
    bne 3b
    adr r5,game_blocks
    mov r7,#8
4:  ldrb r3,[r5],#1
    orr r3,r3,#0x100
    strh r9,[r8]
    strh r9,[r8]
    strh r3,[r8]
    subs r7,r7,#1
    bne 4b
    mov r3,#5
    strh r9,[r8]
    strh r9,[r8]
    strh r3,[r8]
    strh r3,[r8]
    strh r10,[r6]
    bx lr
port: .word 0x09fffffe
magic: .word 0xa55a
waitcnt: .word 0x04000204
ewram_body: .word 0x02001c00
fetch_config:
    .word 0,0
game_blocks:
    .space 8
flash_copy_end:
