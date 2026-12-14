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

#include <string.h>

#include "gbahw.h"
#include "save.h"
#include "util.h"
#include "cheats.h"
#include "nanoprintf.h"
#include "fonts/font_render.h"
#ifdef COMPACT_INGAME_MENU
#include "menu_messages_compact.h"
#else
#include "autogen/menu_messages.h"
#define menu_message(id) msgs[ingame_menu_lang][id]
#endif
#ifndef COMPACT_INGAME_MENU
#include "res/logo.h"
#endif
#include "fatfs/ff.h"
#include "supercard_driver.h"
#ifndef COMPACT_INGAME_MENU
#include "res/icons-menu.h"
#endif
#include "ingame.h"
#include "rtc_speed.h"
#include "rtc_state.h"

#include "directsave.h"

#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define MAX(a,b) ((a) > (b) ? (a) : (b))
#ifdef RESIDENT_IGM
#define MENU_RAM_CODE __attribute__((section(".iwram.text"),noinline))
#define MENU_MEM_INLINE static inline __attribute__((always_inline))
#define MENU_CLOCK_INLINE inline __attribute__((always_inline))
extern unsigned xip_mode;
void xip_set_mode(unsigned mode);
void snapshot_store_system_bank(t_snapshot_system_bank *bank);
void snapshot_load_system_bank(const t_snapshot_system_bank *bank);
#else
#define MENU_RAM_CODE
#define MENU_MEM_INLINE
#define MENU_CLOCK_INLINE
#endif

#define SAVESTATE_VERSION       0x00010000
#define SAVESTATE_VERSION_CHIS  0x00010001

// ASM functions and varibles:
extern unsigned has_rtc_support;
extern unsigned ingame_menu_lang;
extern uint32_t cheat_base_addr;
extern uint32_t menu_anim_speed;
extern uint16_t ingame_menu_palette[8];
extern uint32_t savefile_backups;                // Num of save backups to create
extern uint32_t scratch_base, scratch_size;      // Space to write snapshots (in memory)
extern uint32_t spill_addr;
extern uint32_t capacity_context;
void scatter_restore_borrowed(void);
extern uint32_t spill_header_addr;                      // Spill buffer that gets reloaded on IGM exit
extern uint32_t native_irq_cpsr;
extern char savefile_pattern[256];
extern char savestate_pattern[256];
extern char rtcfile_path[256];

void reset_game();
void reset_fw();
void set_undef_lrsp(uint32_t, uint32_t);
uint32_t get_undef_lr(void);
uint32_t get_undef_sp(void);
void fast_mem_cpy_256(void *dst, const void *src, unsigned count);
void fast_mem_clr_256(void *addr, uint32_t value, unsigned count);
void set_entrypoint_hook(bool process_cheats);
uint32_t *get_cheat_table();

#define MAX_SPEED_OPTS RTC_SPEED_CNT

#define MAX_DISK_SLOTS      5
#define MAX_MEM_SLOTS      32

#define FG_COLOR    16
#define BG_COLOR    17
#define HI_COLOR    18
#define SH_COLOR    19
#define BL_COLOR    20
#define ICON_PAL   128

#define THREEDOTS_WIDTH      9
#define ANIM_INITIAL_WAIT  128

#define SAVE_ICON            0    // Cannot save icon
#define DISK_ICON            1
#define DISK_ICON_DISABLED   2
#define MEM_ICON             3
#define MEM_ICON_DISABLED    4

#define NOSELBAR           240

#define MEM_VRAM_U8            (((volatile  uint8_t *) 0x06000000))
#define MEM_ROM_U8             (((volatile  uint8_t *) 0x08000000))
#define MEM_ROM_U16(off)       (((volatile  uint16_t *) (0x08000000 + (off))))

static unsigned submenu;
static unsigned copt;
static t_dec_date rtc_date;
static unsigned rtc_speed;
static struct {
  const char *msg;
  void (*callback)();
  unsigned opt;
} popup;
static unsigned franim = 0;
static unsigned selbarpos;

const uint8_t animspd_lut[] = {
  2,    //  8 pix/second
  3,    // 12 pix/second
  6,    // 24 pix/second
  8,    // 32 pix/second
  12,   // 48 pix/second
};

static bool diskst_init = false;
static int makepers = -1;
static int state_slot;
static int num_mem_savestates, num_dsk_savestates;
static uint8_t memslot_valid[MAX_MEM_SLOTS] = {0};
static uint8_t diskslot_valid[MAX_DISK_SLOTS] = {0};

MENU_MEM_INLINE void memory_set16(uint16_t *addr, uint16_t value, unsigned count) {
  while (count--)
    *addr++ = value;
}

void memory_copy16(uint16_t *addr, const uint16_t *src, unsigned count) {
  while (count--)
    *addr++ = *src++;
}

MENU_MEM_INLINE void memory_copy32(uint32_t *addr, const uint32_t *src, unsigned count) {
  while (count--)
    *addr++ = *src++;
}


extern void scatter_read(void *,const void *,unsigned);
extern void scatter_write(const void *,void *,unsigned);
static const void *spill_buffer(unsigned offset) { return (const uint8_t*)spill_addr+offset; }

// 主线快照使用速度编号；旧 Chis 快照使用运行时打包值。
static MENU_CLOCK_INLINE void snapshot_store_clock(t_savestate_regs *regs) {
  if (has_rtc_support)
    regs->und_regs[0] = rtc_speed_unpack(regs->und_regs[0]);
}

#ifdef RESIDENT_IGM
static inline __attribute__((always_inline)) void snapshot_restore_clock(uint32_t *und_regs, uint32_t version) {
#else
static void snapshot_restore_context(t_spilled_region *spill, uint32_t version) {
#endif
  if (has_rtc_support) {
    if (version == SAVESTATE_VERSION)
#ifdef RESIDENT_IGM
      {
        static const uint16_t steps[RTC_SPEED_CNT] __attribute__((section(".iwram.rodata"))) = {0, 1, 8, 64, 768, 6144};
        unsigned speed = und_regs[0] < RTC_SPEED_CNT ? und_regs[0] : 0;
        und_regs[0] = (speed << 16) | steps[speed];
      }
    und_regs[2] = RTC_RUNTIME_SIGNATURE;
#else
      spill->und_regs[0] = rtc_speed_pack(spill->und_regs[0]);
    spill->und_regs[2] = RTC_RUNTIME_SIGNATURE;
#endif
  }
#ifndef RESIDENT_IGM
  // 返回适配使用本次读入的上下文，不沿用打开菜单时的标志。
  native_irq_cpsr = spill->cpsr;
#endif
}

#ifdef RESIDENT_IGM
typedef struct {

  uint16_t tm_cnt[4];          // REG_TMxCNT
  uint16_t dma_cnt[4];         // REG_DMAxCNT
  uint16_t dispcnt;
  uint16_t dispstat;
  uint16_t bg_cnt[4];          // REG_BGxCNT
  uint16_t bldcnt;
  uint16_t bldalpha;
  uint32_t soundcnt;

  uint32_t cpu_regs[16];

  uint32_t cpsr;

  uint32_t irq_regs[3];        // SP, LR and SPSR for IRQs mode
  uint32_t fiq_regs[3];        // SP, LR and SPSR for FIQ mode
  uint32_t sup_regs[3];        // SP, LR and SPSR for Supervisor mode
  uint32_t abt_regs[3];        // SP, LR and SPSR for abort mode
  uint32_t und_regs[3];        // SP, LR and SPSR for undefined mode

} t_spilled_prefix;
_Static_assert(sizeof(t_spilled_prefix) == offsetof(t_spilled_region, palette),
               "spill prefix");
void xip_rom_copy(void *, const void *, unsigned);
#endif
// Save state management.

// Savestates take 388 KiB:
// VRAM(96KB) + IWRAM(32KB) + EWRAM(256KB) + PAL/OAM/IO(3KB) + regs... (1KB)
// CPU regs (16 regs) also include CPSR and SPSR (for each mode) and shadow regs.
#define SAVESTATE_SIZE_KB       388
_Static_assert(sizeof(t_savestate_snapshot) == SAVESTATE_SIZE_KB*1024, "Save state size is no bigger than 388KB");

static inline void* get_memslot_addr(unsigned slotnum) {
  return (void*)(scratch_base + ((slotnum * 388) << 10));
}

// The save state is a bit all over the place, since entering the menu only
// swaps some partial state (to save space and be faster).
MENU_RAM_CODE __attribute__((noinline,used,externally_visible)) void take_mem_snapshot(void *buffer) {
#ifdef RESIDENT_IGM
  unsigned saved_mode = xip_mode;
  xip_set_mode(5);
#endif
  // Memory layout in ingame.h

  const t_spilled_region *spill_ptr = (t_spilled_region*)spill_header_addr;
  t_savestate_snapshot *save_ptr = (t_savestate_snapshot*)buffer;

  // Copy the (partially) spilled buffers first.
  scatter_read(save_ptr->iwram,spill_buffer(offsetof(t_spilled_region,low_iwram)),sizeof(spill_ptr->low_iwram));
  scatter_read(save_ptr->ewram,spill_buffer(offsetof(t_spilled_region,low_ewram)),sizeof(spill_ptr->low_ewram));
  scatter_read(save_ptr->vram+VRAM_SPILL_OFFSET,spill_buffer(offsetof(t_spilled_region,low_vram)),sizeof(spill_ptr->low_vram));
  fast_mem_cpy_256(save_ptr->palette, spill_ptr->palette, sizeof(spill_ptr->palette));
  fast_mem_cpy_256(save_ptr->oamem, spill_ptr->oam, sizeof(spill_ptr->oam));

  // Copy the remaining memory chunks (high segments)
  const uint8_t *IWRAM_BUF = (uint8_t*)0x03000000;
  fast_mem_cpy_256(&save_ptr->iwram[sizeof(spill_ptr->low_iwram)], &IWRAM_BUF[sizeof(spill_ptr->low_iwram)],
                   32*1024 - sizeof(spill_ptr->low_iwram));

  const uint8_t *EWRAM_BUF = (uint8_t*)0x02000000;
  fast_mem_cpy_256(&save_ptr->ewram[sizeof(spill_ptr->low_ewram)], &EWRAM_BUF[sizeof(spill_ptr->low_ewram)],
                   256*1024 - sizeof(spill_ptr->low_ewram));

  const uint8_t *VRAM_BUF = (uint8_t*)0x06000000;
  if (VRAM_SPILL_OFFSET) fast_mem_cpy_256(save_ptr->vram, VRAM_BUF, VRAM_SPILL_OFFSET);
  fast_mem_cpy_256(&save_ptr->vram[VRAM_SPILL_OFFSET+sizeof(spill_ptr->low_vram)], &VRAM_BUF[VRAM_SPILL_OFFSET+sizeof(spill_ptr->low_vram)],
                   96*1024 - VRAM_SPILL_OFFSET - sizeof(spill_ptr->low_vram));

  const uint8_t *IORAM_BUF = (uint8_t*)0x04000000;
  fast_mem_cpy_256(save_ptr->ioram, IORAM_BUF, sizeof(save_ptr->ioram));

  // Some I/O registers have been spilled to the spill area, we copy them too.
  t_iomap *siomap = (t_iomap*)save_ptr->ioram;
  siomap->dispcnt  = spill_ptr->dispcnt;
  siomap->dispstat = spill_ptr->dispstat;
  siomap->bldcnt   = spill_ptr->bldcnt;
  siomap->bldalpha = spill_ptr->bldalpha;
  siomap->soundcnt = spill_ptr->soundcnt;
  for (unsigned i = 0; i < 4; i++) {
    siomap->tms[i].tm_cntl = spill_ptr->tm_cnt[i];
    siomap->dma[i].ctrl    = spill_ptr->dma_cnt[i];
    siomap->bg_cnt[i]      = spill_ptr->bg_cnt[i];
  }

  memory_copy32(save_ptr->regs.cpu_regs, spill_ptr->cpu_regs, sizeof(save_ptr->regs.cpu_regs) / 4);

  save_ptr->regs.cpsr = spill_ptr->cpsr;

  memory_copy32(save_ptr->regs.irq_regs, spill_ptr->irq_regs, sizeof(save_ptr->regs.irq_regs) / 4);
  memory_copy32(save_ptr->regs.fiq_regs, spill_ptr->fiq_regs, sizeof(save_ptr->regs.fiq_regs) / 4);
  memory_copy32(save_ptr->regs.sup_regs, spill_ptr->sup_regs, sizeof(save_ptr->regs.sup_regs) / 4);
  memory_copy32(save_ptr->regs.abt_regs, spill_ptr->abt_regs, sizeof(save_ptr->regs.abt_regs) / 4);
  memory_copy32(save_ptr->regs.und_regs, spill_ptr->und_regs, sizeof(save_ptr->regs.und_regs) / 4);
  snapshot_store_clock(&save_ptr->regs);

  // Complete the state by clearing empty regions and completing the header
  memory_set16(save_ptr->header.pad, 0, sizeof(save_ptr->header.pad) / 2);
  memory_set16(save_ptr->regs.pad, 0, sizeof(save_ptr->regs.pad) / 2);
#ifdef RESIDENT_IGM
  snapshot_store_system_bank(&save_ptr->regs.system_bank);
#endif
  save_ptr->header.signature[0] = SIGNATURE_A;
  save_ptr->header.signature[1] = SIGNATURE_B;
  save_ptr->header.signature[2] = SIGNATURE_C;
  save_ptr->header.version = SAVESTATE_VERSION;
#ifdef RESIDENT_IGM
  xip_set_mode(saved_mode);
#endif
}

bool write_rom_buffer(FIL *fd, const void *buffer, unsigned size, void *tmpbuf) {
  // If the IGM is loaded in the higher 16MB of ROM space, the spill buffer
  // and the SD driver cannot be mapped simultaneously. So we just use
  // a tmp buffer to copy/write stuff.
  // tmpbuf is 1024 bytes long, size is a multiple of 1024 bytes.

  const uint8_t* ptr = (uint8_t*)buffer;
  for (unsigned off = 0; off < size; off += 1024) {
#ifdef RESIDENT_IGM
    xip_rom_copy(tmpbuf, &ptr[off], 1024);
#else
    set_supercard_mode(MAPPED_SDRAM, true, false);   // Ensure we can read spill area.
    memory_copy32((uint32_t*)tmpbuf, (uint32_t*)&ptr[off], 1024 / 4);
    set_supercard_mode(MAPPED_SDRAM, true, true);   // So we can write to the SD card
#endif

    UINT wrbytes;
    if (FR_OK != f_write(fd, tmpbuf, 1024, &wrbytes) || wrbytes != 1024)
      return false;
  }

  return true;
}

static bool write_scatter_buffer(FIL *fd,const void *pointer,unsigned size,void *temp) {
  for(unsigned off=0;off<size;off+=1024) {
#ifndef RESIDENT_IGM
    set_supercard_mode(MAPPED_SDRAM,true,false);
#endif
    scatter_read(temp,(const uint8_t*)pointer+off,1024);
#ifndef RESIDENT_IGM
    set_supercard_mode(MAPPED_SDRAM,true,true);
#endif
    UINT count;if(f_write(fd,temp,1024,&count)!=FR_OK||count!=1024)return false;
  }
  return true;
}
static bool read_scatter_buffer(FIL *fd,void *pointer,unsigned size,void *temp) {
  for(unsigned off=0;off<size;off+=1024) {
#ifndef RESIDENT_IGM
    set_supercard_mode(MAPPED_SDRAM,true,true);
#endif
    UINT count;if(f_read(fd,temp,1024,&count)!=FR_OK||count!=1024)return false;
#ifndef RESIDENT_IGM
    set_supercard_mode(MAPPED_SDRAM,true,false);
#endif
    scatter_write(temp,(uint8_t*)pointer+off,1024);
  }
#ifdef RESIDENT_IGM
  return true;
#else
  set_supercard_mode(MAPPED_SDRAM,true,true);return true;
#endif
}

// Same as above but we write directly to disk.
bool writefd_mem_snapshot(FIL *fd) {
  // Must write stuff in order, ideally in chunks multiple of 512 bytes.
  union {
    t_savestate_header header;
    t_savestate_regs regs;
    t_iomap iomap;
    uint8_t buf[1024];
  } tmp;
  _Static_assert(sizeof(tmp.header) == 512, "The header structure is 512 bytes in size");
  _Static_assert(sizeof(tmp.regs) == 512, "The regs structure is 512 bytes in size");
  _Static_assert(sizeof(tmp.iomap) == 1024, "The I/O structure is 1024 bytes in size");
  UINT wrbytes;
  const t_spilled_region *spill_ptr = (t_spilled_region*)spill_header_addr;

  memset(&tmp.header, 0, sizeof(tmp.header));
  tmp.header.signature[0] = SIGNATURE_A;
  tmp.header.signature[1] = SIGNATURE_B;
  tmp.header.signature[2] = SIGNATURE_C;
  tmp.header.version = SAVESTATE_VERSION;
  if (FR_OK != f_write(fd, &tmp.header, sizeof(tmp.header), &wrbytes) || wrbytes != sizeof(tmp.header))
    return false;

#ifdef RESIDENT_IGM
  t_spilled_prefix prefix;
  xip_rom_copy(&prefix, spill_ptr, sizeof(prefix));
#else
  set_supercard_mode(MAPPED_SDRAM, true, false);   // Ensure we can read spill area.
#endif
  memset(&tmp.regs, 0, sizeof(tmp.regs));
#ifdef RESIDENT_IGM
  tmp.regs.cpsr = prefix.cpsr;
  memory_copy32(tmp.regs.cpu_regs, prefix.cpu_regs, sizeof(tmp.regs.cpu_regs) / 4);
  memory_copy32(tmp.regs.irq_regs, prefix.irq_regs, sizeof(tmp.regs.irq_regs) / 4);
  memory_copy32(tmp.regs.fiq_regs, prefix.fiq_regs, sizeof(tmp.regs.fiq_regs) / 4);
  memory_copy32(tmp.regs.sup_regs, prefix.sup_regs, sizeof(tmp.regs.sup_regs) / 4);
  memory_copy32(tmp.regs.abt_regs, prefix.abt_regs, sizeof(tmp.regs.abt_regs) / 4);
  memory_copy32(tmp.regs.und_regs, prefix.und_regs, sizeof(tmp.regs.und_regs) / 4);
#else
  tmp.regs.cpsr = spill_ptr->cpsr;
  memory_copy32(tmp.regs.cpu_regs, spill_ptr->cpu_regs, sizeof(tmp.regs.cpu_regs) / 4);
  memory_copy32(tmp.regs.irq_regs, spill_ptr->irq_regs, sizeof(tmp.regs.irq_regs) / 4);
  memory_copy32(tmp.regs.fiq_regs, spill_ptr->fiq_regs, sizeof(tmp.regs.fiq_regs) / 4);
  memory_copy32(tmp.regs.sup_regs, spill_ptr->sup_regs, sizeof(tmp.regs.sup_regs) / 4);
  memory_copy32(tmp.regs.abt_regs, spill_ptr->abt_regs, sizeof(tmp.regs.abt_regs) / 4);
  memory_copy32(tmp.regs.und_regs, spill_ptr->und_regs, sizeof(tmp.regs.und_regs) / 4);
#endif
  snapshot_store_clock(&tmp.regs);
#ifdef RESIDENT_IGM
  snapshot_store_system_bank(&tmp.regs.system_bank);
#endif
#ifndef RESIDENT_IGM
  set_supercard_mode(MAPPED_SDRAM, true, true);   // So we can write to the SD card
#endif
  if (FR_OK != f_write(fd, &tmp.regs, sizeof(tmp.regs), &wrbytes) || wrbytes != sizeof(tmp.regs))
    return false;

  // Write the I/O RAM but patch in the spilled registers too.
  const uint32_t *IORAM_BUF = (uint32_t*)0x04000000;
  memory_copy32((uint32_t*)&tmp.iomap, IORAM_BUF, 1024 / 4);
#ifdef RESIDENT_IGM
  tmp.iomap.dispcnt  = prefix.dispcnt;
  tmp.iomap.dispstat = prefix.dispstat;
  tmp.iomap.bldcnt   = prefix.bldcnt;
  tmp.iomap.bldalpha = prefix.bldalpha;
  tmp.iomap.soundcnt = prefix.soundcnt;
#else
  set_supercard_mode(MAPPED_SDRAM, true, false);   // Ensure we can read spill area.
  tmp.iomap.dispcnt  = spill_ptr->dispcnt;
  tmp.iomap.dispstat = spill_ptr->dispstat;
  tmp.iomap.bldcnt   = spill_ptr->bldcnt;
  tmp.iomap.bldalpha = spill_ptr->bldalpha;
  tmp.iomap.soundcnt = spill_ptr->soundcnt;
#endif
  for (unsigned i = 0; i < 4; i++) {
#ifdef RESIDENT_IGM
    tmp.iomap.tms[i].tm_cntl = prefix.tm_cnt[i];
    tmp.iomap.dma[i].ctrl    = prefix.dma_cnt[i];
    tmp.iomap.bg_cnt[i]      = prefix.bg_cnt[i];
#else
    tmp.iomap.tms[i].tm_cntl = spill_ptr->tm_cnt[i];
    tmp.iomap.dma[i].ctrl    = spill_ptr->dma_cnt[i];
    tmp.iomap.bg_cnt[i]      = spill_ptr->bg_cnt[i];
#endif
  }
#ifndef RESIDENT_IGM
  set_supercard_mode(MAPPED_SDRAM, true, true);   // So we can write to the SD card
#endif
  if (FR_OK != f_write(fd, &tmp.iomap, sizeof(tmp.iomap), &wrbytes) || wrbytes != sizeof(tmp.iomap))
    return false;

  if (!write_rom_buffer(fd, spill_ptr->palette, sizeof(spill_ptr->palette), tmp.buf))
    return false;

  if (!write_rom_buffer(fd, spill_ptr->oam, sizeof(spill_ptr->oam), tmp.buf))
    return false;

  // VRAM, spilled, then actual data
  const uint8_t *VRAM_BUF = (uint8_t*)0x06000000;
  const unsigned highsize = 96*1024 - VRAM_SPILL_OFFSET - sizeof(spill_ptr->low_vram);

  if (VRAM_SPILL_OFFSET && !write_rom_buffer(fd, VRAM_BUF, VRAM_SPILL_OFFSET, tmp.buf))
    return false;
  if (!write_scatter_buffer(fd, (void*)spill_buffer(offsetof(t_spilled_region,low_vram)), sizeof(spill_ptr->low_vram), tmp.buf))
    return false;
  if (FR_OK != f_write(fd, &VRAM_BUF[VRAM_SPILL_OFFSET+sizeof(spill_ptr->low_vram)], highsize, &wrbytes) || wrbytes != highsize)
    return false;

  // Same for IWRAM and EWRAM
  const uint8_t *IWRAM_BUF = (uint8_t*)0x03000000;
  const unsigned highsize2 = 32*1024 - sizeof(spill_ptr->low_iwram);
  if (!write_scatter_buffer(fd, (void*)spill_buffer(offsetof(t_spilled_region,low_iwram)), sizeof(spill_ptr->low_iwram), tmp.buf))
    return false;
  if (FR_OK != f_write(fd, &IWRAM_BUF[sizeof(spill_ptr->low_iwram)], highsize2, &wrbytes) || wrbytes != highsize2)
    return false;

  const uint8_t *EWRAM_BUF = (uint8_t*)0x02000000;
  const unsigned highsize3 = 256*1024 - sizeof(spill_ptr->low_ewram);
  if (!write_scatter_buffer(fd, (void*)spill_buffer(offsetof(t_spilled_region,low_ewram)), sizeof(spill_ptr->low_ewram), tmp.buf))
    return false;
  if (FR_OK != f_write(fd, &EWRAM_BUF[sizeof(spill_ptr->low_ewram)], highsize3, &wrbytes) || wrbytes != highsize3)
    return false;

  return true;
}

// Writes an in-memory state to disk. The format is the same, so a simple write is enough.
bool writefd_mem_snapshot_clone(FIL *fd, const void *buffer, unsigned size) {
  uint32_t tmp[1024/4];
  return write_rom_buffer(fd, buffer, size, tmp);
}


MENU_RAM_CODE __attribute__((noinline,used,externally_visible)) bool load_mem_snapshot(const void *buffer) {
#ifdef RESIDENT_IGM
  unsigned saved_mode = xip_mode;
  xip_set_mode(5);
#endif

  t_spilled_region *spill_ptr = (t_spilled_region*)spill_header_addr;
  const t_savestate_snapshot *save_ptr = (t_savestate_snapshot*)buffer;

  if (save_ptr->header.signature[0] != SIGNATURE_A ||
      save_ptr->header.signature[1] != SIGNATURE_B ||
      save_ptr->header.signature[2] != SIGNATURE_C) {
#ifdef RESIDENT_IGM
    xip_set_mode(saved_mode);
#endif
    return false;
  }

  if (save_ptr->header.version != SAVESTATE_VERSION &&
      save_ptr->header.version != SAVESTATE_VERSION_CHIS) {
#ifdef RESIDENT_IGM
    xip_set_mode(saved_mode);
#endif
    return false;
  }

  // Copy the (partially) spilled buffers first.
  scatter_write(save_ptr->iwram,(void*)spill_buffer(offsetof(t_spilled_region,low_iwram)),sizeof(spill_ptr->low_iwram));
  scatter_write(save_ptr->ewram,(void*)spill_buffer(offsetof(t_spilled_region,low_ewram)),sizeof(spill_ptr->low_ewram));
  scatter_write(save_ptr->vram+VRAM_SPILL_OFFSET,(void*)spill_buffer(offsetof(t_spilled_region,low_vram)),sizeof(spill_ptr->low_vram));
  fast_mem_cpy_256(spill_ptr->palette, save_ptr->palette, sizeof(spill_ptr->palette));
  fast_mem_cpy_256(spill_ptr->oam, save_ptr->oamem, sizeof(spill_ptr->oam));

  // Copy the remaining memory chunks (high segments)
  uint8_t *IWRAM_BUF = (uint8_t*)0x03000000;
  fast_mem_cpy_256(&IWRAM_BUF[sizeof(spill_ptr->low_iwram)], &save_ptr->iwram[sizeof(spill_ptr->low_iwram)],
                   32*1024 - sizeof(spill_ptr->low_iwram));

  uint8_t *EWRAM_BUF = (uint8_t*)0x02000000;
  fast_mem_cpy_256(&EWRAM_BUF[sizeof(spill_ptr->low_ewram)], &save_ptr->ewram[sizeof(spill_ptr->low_ewram)],
                   256*1024 - sizeof(spill_ptr->low_ewram));

  uint8_t *VRAM_BUF = (uint8_t*)0x06000000;
  if (VRAM_SPILL_OFFSET) fast_mem_cpy_256(VRAM_BUF, save_ptr->vram, VRAM_SPILL_OFFSET);
  fast_mem_cpy_256(&VRAM_BUF[VRAM_SPILL_OFFSET+sizeof(spill_ptr->low_vram)], &save_ptr->vram[VRAM_SPILL_OFFSET+sizeof(spill_ptr->low_vram)],
                   96*1024 - VRAM_SPILL_OFFSET - sizeof(spill_ptr->low_vram));

  // Write spilled-area I/O regs so they can be restored at menu-exit point.
  const t_iomap *saved_io = (t_iomap*)save_ptr->ioram;
  spill_ptr->dispcnt  = saved_io->dispcnt;
  spill_ptr->dispstat = saved_io->dispstat;
  spill_ptr->bldcnt   = saved_io->bldcnt;
  spill_ptr->bldalpha = saved_io->bldalpha;
  spill_ptr->soundcnt = saved_io->soundcnt;
  for (unsigned i = 0; i < 4; i++) {
    spill_ptr->tm_cnt[i]  = saved_io->tms[i].tm_cntl;
    spill_ptr->dma_cnt[i] = saved_io->dma[i].ctrl;
    spill_ptr->bg_cnt[i]  = saved_io->bg_cnt[i];
  }

  // We cannot restore the full I/O space, many read only, write only and weird registers.
  // Let's restore them a bit more selectively.
  t_iomap *curr_ro_io = (t_iomap*)0x04000000;
  curr_ro_io->winin  = saved_io->winin;            // LCD registers (the rest are write only!)
  curr_ro_io->winout = saved_io->winout;
  curr_ro_io->sound1cnt   = saved_io->sound1cnt;   // Sound registers
  curr_ro_io->sound1cnt_x = saved_io->sound1cnt_x;
  curr_ro_io->sound2cnt_l = saved_io->sound2cnt_l;
  curr_ro_io->sound3cnt   = saved_io->sound3cnt;
  curr_ro_io->sound3cnt_x = saved_io->sound3cnt_x;
  curr_ro_io->sound4cnt_l = saved_io->sound4cnt_l;
  curr_ro_io->soundcnt_x  = saved_io->soundcnt_x;
  curr_ro_io->keycnt  = saved_io->keycnt;          // Input regs
  curr_ro_io->reg_ie  = saved_io->reg_ie;          // IRQ regs
  curr_ro_io->master_ie  = saved_io->master_ie;

  for (unsigned i = 0; i < 4; i++)                 // Timers
    curr_ro_io->tms[i].tm_cnth  = saved_io->tms[i].tm_cnth;

  // TODO: Restore SIO registers too?

  // Register restore
  memory_copy32(spill_ptr->cpu_regs, save_ptr->regs.cpu_regs, sizeof(save_ptr->regs.cpu_regs) / 4);
  spill_ptr->cpsr = save_ptr->regs.cpsr;

  memory_copy32(spill_ptr->irq_regs, save_ptr->regs.irq_regs, sizeof(save_ptr->regs.irq_regs) / 4);
  memory_copy32(spill_ptr->fiq_regs, save_ptr->regs.fiq_regs, sizeof(save_ptr->regs.fiq_regs) / 4);
  memory_copy32(spill_ptr->sup_regs, save_ptr->regs.sup_regs, sizeof(save_ptr->regs.sup_regs) / 4);
  memory_copy32(spill_ptr->abt_regs, save_ptr->regs.abt_regs, sizeof(save_ptr->regs.abt_regs) / 4);
  memory_copy32(spill_ptr->und_regs, save_ptr->regs.und_regs, sizeof(save_ptr->regs.und_regs) / 4);
#ifdef RESIDENT_IGM
  snapshot_restore_clock(spill_ptr->und_regs, save_ptr->header.version);
  snapshot_load_system_bank(&save_ptr->regs.system_bank);
  native_irq_cpsr = spill_ptr->cpsr;
  xip_set_mode(saved_mode);
#else
  snapshot_restore_context(spill_ptr, save_ptr->header.version);
#endif

  return true;
}


bool read_rom_buffer(FIL *fd, void *buffer, unsigned size, void *tmpbuf) {
  // Similar to write_rom_buffer, but just in the other direction.
  uint8_t* ptr = (uint8_t*)buffer;
  for (unsigned off = 0; off < size; off += 1024) {
#ifndef RESIDENT_IGM
    set_supercard_mode(MAPPED_SDRAM, true, true);   // So we can read from the SD card
#endif

    UINT rdbytes;
    if (FR_OK != f_read(fd, tmpbuf, 1024, &rdbytes) || rdbytes != 1024)
      return false;

#ifdef RESIDENT_IGM
    xip_rom_copy(&ptr[off], tmpbuf, 1024);
#else
    set_supercard_mode(MAPPED_SDRAM, true, false);   // Ensure we can write spill area.
    memory_copy32((uint32_t*)&ptr[off], (uint32_t*)tmpbuf, 1024 / 4);
#endif
  }

#ifndef RESIDENT_IGM
  set_supercard_mode(MAPPED_SDRAM, true, true);   // So we can read from the SD card
#endif
  return true;
}


bool readfd_mem_snapshot(FIL *fd) {

  t_spilled_region *spill_ptr = (t_spilled_region*)spill_header_addr;

  union {
    t_savestate_header header;
    t_savestate_regs regs;
    t_iomap iomap;
    uint8_t buf[1024];
  } tmp;
  _Static_assert(sizeof(tmp.header) == 512, "The header structure is 512 bytes in size");
  _Static_assert(sizeof(tmp.regs) == 512, "The regs structure is 512 bytes in size");
  _Static_assert(sizeof(tmp.iomap) == 1024, "The I/O structure is 1024 bytes in size");
  UINT rdbytes;

  if (FR_OK != f_read(fd, &tmp.header, sizeof(tmp.header), &rdbytes) || rdbytes != sizeof(tmp.header))
    return false;

  if (tmp.header.signature[0] != SIGNATURE_A ||
      tmp.header.signature[1] != SIGNATURE_B ||
      tmp.header.signature[2] != SIGNATURE_C)
    return false;

  if (tmp.header.version != SAVESTATE_VERSION &&
      tmp.header.version != SAVESTATE_VERSION_CHIS)
    return false;
  uint32_t version = tmp.header.version;

  if (FR_OK != f_read(fd, &tmp.regs, sizeof(tmp.regs), &rdbytes) || rdbytes != sizeof(tmp.regs))
    return false;

#ifdef RESIDENT_IGM
  t_spilled_prefix prefix;
  prefix.cpsr = tmp.regs.cpsr;
  const t_snapshot_system_bank system_bank = tmp.regs.system_bank;
  memory_copy32(prefix.cpu_regs, tmp.regs.cpu_regs, sizeof(tmp.regs.cpu_regs) / 4);
  memory_copy32(prefix.irq_regs, tmp.regs.irq_regs, sizeof(tmp.regs.irq_regs) / 4);
  memory_copy32(prefix.fiq_regs, tmp.regs.fiq_regs, sizeof(tmp.regs.fiq_regs) / 4);
  memory_copy32(prefix.sup_regs, tmp.regs.sup_regs, sizeof(tmp.regs.sup_regs) / 4);
  memory_copy32(prefix.abt_regs, tmp.regs.abt_regs, sizeof(tmp.regs.abt_regs) / 4);
  memory_copy32(prefix.und_regs, tmp.regs.und_regs, sizeof(tmp.regs.und_regs) / 4);
  snapshot_restore_clock(prefix.und_regs, version);
  const unsigned regs_offset = offsetof(t_spilled_prefix, cpu_regs);
  xip_rom_copy((uint8_t*)spill_ptr + regs_offset, prefix.cpu_regs, sizeof(prefix) - regs_offset);
  native_irq_cpsr = prefix.cpsr;
#else
  set_supercard_mode(MAPPED_SDRAM, true, false);   // Ensure we can write spill area.
  spill_ptr->cpsr = tmp.regs.cpsr;
  memory_copy32(spill_ptr->cpu_regs, tmp.regs.cpu_regs, sizeof(tmp.regs.cpu_regs) / 4);
  memory_copy32(spill_ptr->irq_regs, tmp.regs.irq_regs, sizeof(tmp.regs.irq_regs) / 4);
  memory_copy32(spill_ptr->fiq_regs, tmp.regs.fiq_regs, sizeof(tmp.regs.fiq_regs) / 4);
  memory_copy32(spill_ptr->sup_regs, tmp.regs.sup_regs, sizeof(tmp.regs.sup_regs) / 4);
  memory_copy32(spill_ptr->abt_regs, tmp.regs.abt_regs, sizeof(tmp.regs.abt_regs) / 4);
  memory_copy32(spill_ptr->und_regs, tmp.regs.und_regs, sizeof(tmp.regs.und_regs) / 4);
  snapshot_restore_context(spill_ptr, version);
  set_supercard_mode(MAPPED_SDRAM, true, true);   // So we can read from the SD card
#endif

  if (FR_OK != f_read(fd, &tmp.iomap, sizeof(tmp.iomap), &rdbytes) || rdbytes != sizeof(tmp.iomap))
    return false;

#ifdef RESIDENT_IGM
  prefix.dispcnt  = tmp.iomap.dispcnt;
  prefix.dispstat = tmp.iomap.dispstat;
  prefix.bldcnt   = tmp.iomap.bldcnt;
  prefix.bldalpha = tmp.iomap.bldalpha;
  prefix.soundcnt = tmp.iomap.soundcnt;
#else
  set_supercard_mode(MAPPED_SDRAM, true, false);   // Ensure we can write spill area.
  spill_ptr->dispcnt  = tmp.iomap.dispcnt;
  spill_ptr->dispstat = tmp.iomap.dispstat;
  spill_ptr->bldcnt   = tmp.iomap.bldcnt;
  spill_ptr->bldalpha = tmp.iomap.bldalpha;
  spill_ptr->soundcnt = tmp.iomap.soundcnt;
#endif
  for (unsigned i = 0; i < 4; i++) {
#ifdef RESIDENT_IGM
    prefix.tm_cnt[i]  = tmp.iomap.tms[i].tm_cntl;
    prefix.dma_cnt[i] = tmp.iomap.dma[i].ctrl;
    prefix.bg_cnt[i]  = tmp.iomap.bg_cnt[i];
#else
    spill_ptr->tm_cnt[i]  = tmp.iomap.tms[i].tm_cntl;
    spill_ptr->dma_cnt[i] = tmp.iomap.dma[i].ctrl;
    spill_ptr->bg_cnt[i]  = tmp.iomap.bg_cnt[i];
#endif
  }
#ifdef RESIDENT_IGM

  xip_rom_copy(spill_ptr, &prefix, regs_offset);
#endif

  t_iomap *curr_ro_io = (t_iomap*)0x04000000;
  curr_ro_io->winin  = tmp.iomap.winin;            // LCD registers (the rest are write only!)
  curr_ro_io->winout = tmp.iomap.winout;
  curr_ro_io->sound1cnt   = tmp.iomap.sound1cnt;   // Sound registers
  curr_ro_io->sound1cnt_x = tmp.iomap.sound1cnt_x;
  curr_ro_io->sound2cnt_l = tmp.iomap.sound2cnt_l;
  curr_ro_io->sound3cnt   = tmp.iomap.sound3cnt;
  curr_ro_io->sound3cnt_x = tmp.iomap.sound3cnt_x;
  curr_ro_io->sound4cnt_l = tmp.iomap.sound4cnt_l;
  curr_ro_io->soundcnt_x  = tmp.iomap.soundcnt_x;
  curr_ro_io->keycnt  = tmp.iomap.keycnt;          // Input regs
  curr_ro_io->reg_ie  = tmp.iomap.reg_ie;          // IRQ regs
  curr_ro_io->master_ie  = tmp.iomap.master_ie;

  for (unsigned i = 0; i < 4; i++)                 // Timers
    curr_ro_io->tms[i].tm_cnth  = tmp.iomap.tms[i].tm_cnth;

  if (!read_rom_buffer(fd, spill_ptr->palette, sizeof(spill_ptr->palette), tmp.buf))
    return false;

  if (!read_rom_buffer(fd, spill_ptr->oam, sizeof(spill_ptr->oam), tmp.buf))
    return false;

  // Use aux function for OAM/VRAM since they don't take byte writes nicely.
  // VRAM, spilled, then actual data
  uint8_t *VRAM_BUF = (uint8_t*)0x06000000;
  const unsigned highsize = 96*1024 - VRAM_SPILL_OFFSET - sizeof(spill_ptr->low_vram);
  if (VRAM_SPILL_OFFSET && !read_rom_buffer(fd, VRAM_BUF, VRAM_SPILL_OFFSET, tmp.buf))
    return false;
  if (!read_scatter_buffer(fd, (void*)spill_buffer(offsetof(t_spilled_region,low_vram)), sizeof(spill_ptr->low_vram), tmp.buf))
    return false;
  if (!read_rom_buffer(fd, &VRAM_BUF[VRAM_SPILL_OFFSET+sizeof(spill_ptr->low_vram)], highsize, tmp.buf))
    return false;

  // Same for IWRAM and EWRAM
  uint8_t *IWRAM_BUF = (uint8_t*)0x03000000;
  const unsigned highsize2 = 32*1024 - sizeof(spill_ptr->low_iwram);
  if (!read_scatter_buffer(fd, (void*)spill_buffer(offsetof(t_spilled_region,low_iwram)), sizeof(spill_ptr->low_iwram), tmp.buf))
    return false;
  if (FR_OK != f_read(fd, &IWRAM_BUF[sizeof(spill_ptr->low_iwram)], highsize2, &rdbytes) || rdbytes != highsize2)
    return false;

  uint8_t *EWRAM_BUF = (uint8_t*)0x02000000;
  const unsigned highsize3 = 256*1024 - sizeof(spill_ptr->low_ewram);
  if (!read_scatter_buffer(fd, (void*)spill_buffer(offsetof(t_spilled_region,low_ewram)), sizeof(spill_ptr->low_ewram), tmp.buf))
    return false;
  if (FR_OK != f_read(fd, &EWRAM_BUF[sizeof(spill_ptr->low_ewram)], highsize3, &rdbytes) || rdbytes != highsize3)
    return false;

#ifdef RESIDENT_IGM
  snapshot_load_system_bank(&system_bank);
#endif
  return true;
}

#ifdef COMPACT_INGAME_MENU
#include "menu_compact_render.h"
static void draw_hline(uint8_t *fb,unsigned x,unsigned y,unsigned w,uint16_t col) { compact_rect(x,y,w,2,col==BG_COLOR?0:1); }
static void draw_vline(uint8_t *fb,unsigned x,unsigned y,unsigned h,uint16_t col) { compact_rect(x,y,2,h,col==BG_COLOR?0:1); }
void draw_text(const char *t,uint8_t *fb,unsigned x,unsigned y,unsigned color) {
  compact_text(t,x,y,0,SCREEN_WIDTH,color==SH_COLOR);
}
static void draw_text_ovf(const char *t,volatile uint8_t *fb,unsigned x,unsigned y,unsigned maxw,unsigned color) {
  compact_text(t,x,y,0,maxw,color==SH_COLOR);
}
static void draw_text_ovf_rotate(const char *t,volatile uint8_t *fb,unsigned x,unsigned y,unsigned maxw,unsigned color) {
  static unsigned skip;
  unsigned width=font_width(t),limit=width>maxw?width-maxw:0;
  // Manual L/R scrolling exposes every column of long cheat names.
  if(!franim)skip=0;
  if((REG_KEYINPUT&KEY_BUTTR)==0)skip=MIN(skip+2,limit);
  if((REG_KEYINPUT&KEY_BUTTL)==0)skip=skip>2?skip-2:0;
  skip=MIN(skip,limit);
  compact_text(t,x,y,skip,maxw,color==SH_COLOR);
}
void draw_text_center(const char *t,uint8_t *fb,unsigned x,unsigned y,unsigned color) {
  unsigned w=font_width(t);draw_text(t,fb,w/2>x?0:x-w/2,y,color);
}
void draw_popup(uint8_t *fb) {
  unsigned top=popup.callback?56:64,bottom=popup.callback?104:96;
  compact_rect(0,top,SCREEN_WIDTH,bottom-top,0);
  compact_rect(0,top,SCREEN_WIDTH,1,1);
  compact_rect(0,bottom-1,SCREEN_WIDTH,1,1);
  draw_text_center(popup.msg,fb,120,top+8,HI_COLOR);
  if(popup.callback) {
    draw_text_center(menu_message(IMENU_QC1_YES),fb,80,top+24,HI_COLOR);
    draw_text_center(menu_message(IMENU_QC0_NO),fb,160,top+24,HI_COLOR);
    draw_text(">",fb,popup.opt?60:140,top+24,HI_COLOR);
  }
  selbarpos=NOSELBAR;
}
#else
static void draw_hline(uint8_t *fb, unsigned x, unsigned y, unsigned w, uint16_t col) {
  memory_set16((uint16_t*)&fb[x + y * SCREEN_WIDTH], dup8(col), w / 2);
  memory_set16((uint16_t*)&fb[x + (y+1) * SCREEN_WIDTH], dup8(col), w / 2);
}
static void draw_vline(uint8_t *fb, unsigned x, unsigned y, unsigned h, uint16_t col) {
  for (unsigned i = 0; i < h; i++)
    *(uint16_t*)&fb[x + (y + i) * SCREEN_WIDTH] = dup8(col);
}

void draw_text(const char *t, uint8_t *fb, unsigned x, unsigned y, unsigned color) {
  uint8_t *basept = (uint8_t*)&fb[y * SCREEN_WIDTH + x];
  draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, color);
}

static void draw_text_ovf(const char *t, volatile uint8_t *frame, unsigned x, unsigned y, unsigned maxw, unsigned color) {
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x];
  unsigned twidth = font_width(t);
  if (twidth <= maxw)
    draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, color);
  else {
    char tmpbuf[256];
    unsigned numchars = font_width_cap(t, maxw - THREEDOTS_WIDTH);
    memcpy(tmpbuf, t, numchars);
    memcpy(&tmpbuf[numchars], "...", 4);
    draw_text_idx8_bus16(tmpbuf, basept, SCREEN_WIDTH, color);
  }
}

static void draw_text_ovf_rotate(const char *t, volatile uint8_t *frame, unsigned x, unsigned y, unsigned maxw, unsigned color) {
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x];
  unsigned twidth = font_width(t);
  if (twidth <= maxw)
    draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, color);
  else {
    unsigned anim = franim > ANIM_INITIAL_WAIT ? (franim - ANIM_INITIAL_WAIT) >> 4 : 0;

    // Wrap around once the text end reaches the mid point aprox.
    char tmpbuf[540];
    strcpy(tmpbuf, t);
    strcat(tmpbuf, "      ");
    unsigned pixw = font_width(tmpbuf);
    if (anim > pixw)
      franim = ANIM_INITIAL_WAIT + ((anim - pixw) << 4);
    strcat(tmpbuf, t);

    draw_text_idx8_bus16_range(tmpbuf, basept, anim, maxw, SCREEN_WIDTH, color);
  }
}

void draw_text_center(const char *t, uint8_t *fb, unsigned x, unsigned y, unsigned color) {
  unsigned tw = font_width(t);
  unsigned cx = x - tw / 2;
  uint8_t *basept = (uint8_t*)&fb[y * SCREEN_WIDTH + cx];
  draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, color);
}

void draw_popup(uint8_t *fb) {
  unsigned topy = popup.callback ? SCREEN_HEIGHT / 2 - 24 : SCREEN_HEIGHT / 2 - 16;
  unsigned boty = popup.callback ? SCREEN_HEIGHT / 2 + 24 : SCREEN_HEIGHT / 2 + 16;

  memory_set16((uint16_t*)&fb[SCREEN_WIDTH * topy], dup8(FG_COLOR), SCREEN_WIDTH * (boty - topy) / 2);
  draw_hline(fb, 0, topy, SCREEN_WIDTH, HI_COLOR);
  draw_hline(fb, 0, boty - 2, SCREEN_WIDTH, HI_COLOR);

  draw_text_center(popup.msg, fb, SCREEN_WIDTH/2, topy + 8, HI_COLOR);
  if (popup.callback) {
    draw_text_center(menu_message(IMENU_QC1_YES), fb, SCREEN_WIDTH/3,   topy + 24, HI_COLOR);
    draw_text_center(menu_message(IMENU_QC0_NO),  fb, SCREEN_WIDTH*2/3, topy + 24, HI_COLOR);
    unsigned cx = SCREEN_WIDTH / 3 * (2 - popup.opt) - font_width(menu_message(IMENU_QC0_NO + popup.opt)) / 2;
    draw_text("⯈", fb, cx - 10, topy + 24, HI_COLOR);
  }
  selbarpos = NOSELBAR;   // Disable bar to ensure we do not overdraw
}

#endif

void draw_main_menu(uint8_t *fb, unsigned framen) {
#ifdef COMPACT_INGAME_MENU
  unsigned first=copt<4?0:2;
  bool enabled[]={true,true,savefile_pattern[0],num_mem_savestates||num_dsk_savestates,has_rtc_support,cheat_base_addr};
  for(unsigned i=0;i<4;++i)
    draw_text(menu_message(IMENU_MAIN0_BACK_GAME+first+i),fb,24,28+16*i,enabled[first+i]?HI_COLOR:SH_COLOR);
  char page[16];npf_snprintf(page,sizeof(page),"%u-%u/6",first+1,first+4);
  draw_text_center(page,fb,120,92,HI_COLOR);
  selbarpos=28+16*(copt-first);
#else
  bool havess = num_mem_savestates || num_dsk_savestates;
  draw_text(menu_message(IMENU_MAIN0_BACK_GAME),  fb, 24, 36 + 19*0, HI_COLOR);
  draw_text(menu_message(IMENU_MAIN1_RESET),      fb, 24, 36 + 19*1, HI_COLOR);
  draw_text(menu_message(IMENU_MAIN2_FLUSH_SAVE), fb, 24, 36 + 19*2, !savefile_pattern[0] ? SH_COLOR : HI_COLOR);
  draw_text(menu_message(IMENU_MAIN3_SSTATE),     fb, 24, 36 + 19*3, !havess ? SH_COLOR : HI_COLOR);
  draw_text(menu_message(IMENU_MAIN4_RTC),        fb, 24, 36 + 19*4, !has_rtc_support ? SH_COLOR : HI_COLOR);
  draw_text(menu_message(IMENU_MAIN5_CHEATS),     fb, 24, 36 + 19*5, !cheat_base_addr ? SH_COLOR : HI_COLOR);

  selbarpos = 36 + 19*copt;
#endif
}

void draw_reset_menu(uint8_t *fb, unsigned framen) {
#ifdef COMPACT_INGAME_MENU
  for(unsigned i=0;i<3;++i)draw_text(menu_message(IMENU_RST0_GAME+i),fb,24,28+16*i,HI_COLOR);
  draw_text(menu_message(IMENU_GOBACK),fb,24,76,HI_COLOR);
  selbarpos=28+16*copt;
#else
  for (unsigned i = 0; i <= IMENU_RST2_DEVSKIP - IMENU_RST0_GAME; i++)
    draw_text(menu_message(IMENU_RST0_GAME + i),  fb, 24, 36 + 19*i, HI_COLOR);
  draw_text(menu_message(IMENU_GOBACK), fb, 24, 93, HI_COLOR);

  selbarpos = 36 + 19*copt;
#endif
}

void draw_save_menu(uint8_t *fb, unsigned framen) {
#ifdef COMPACT_INGAME_MENU
  for(unsigned i=0;i<3;++i)draw_text(menu_message(IMENU_SAVE0_OW+i),fb,24,28+16*i,HI_COLOR);
  draw_text(menu_message(IMENU_GOBACK),fb,24,76,HI_COLOR);
  selbarpos=28+16*copt;
#else
  for (unsigned i = 0; i <= IMENU_SAVE2_RST - IMENU_SAVE0_OW; i++)
    draw_text(menu_message(i + IMENU_SAVE0_OW),  fb, 24, 36 + 19*i, HI_COLOR);
  draw_text(menu_message(IMENU_GOBACK), fb, 24, 93, HI_COLOR);

  selbarpos = 36 + 19*copt;
#endif
}

void draw_rtc_menu(uint8_t *fb, unsigned framen) {
  char thour[3] = {'0' + rtc_date.hour/10, '0' + rtc_date.hour%10, 0};
  char tmins[3] = {'0' + rtc_date.min /10, '0' + rtc_date.min%10, 0};
  char tdays[3] = {'0' + rtc_date.day /10, '0' + rtc_date.day%10, 0};
  char tmont[3] = {'0' + rtc_date.month/10, '0' + rtc_date.month%10, 0};
  char tyear[5] = {'2', '0', '0' + rtc_date.year/10, '0' + rtc_date.year%10, 0};
#ifdef COMPACT_INGAME_MENU
  const unsigned date_y=28;
  if(copt<5) {
    const uint8_t cox[]={68,103,127,156,178};
    draw_text_center("^",fb,cox[copt],44,HI_COLOR);
  } else if(copt==5)draw_text(">",fb,2,64,HI_COLOR);
  else selbarpos=88;
#else
  const unsigned date_y=56;
#endif
  draw_text(tyear, fb,  54, date_y, HI_COLOR);
  draw_text("-",   fb,  86, date_y, HI_COLOR);
  draw_text(tmont, fb,  95, date_y, HI_COLOR);
  draw_text("-",   fb, 111, date_y, HI_COLOR);
  draw_text(tdays, fb, 120, date_y, HI_COLOR);
  draw_text(thour, fb, 148, date_y, HI_COLOR);
  draw_text(":",   fb, 165, date_y, HI_COLOR);
  draw_text(tmins, fb, 170, date_y, HI_COLOR);

#ifndef COMPACT_INGAME_MENU
  if (copt < 5) {
    const uint8_t cox[] = {
      68, 103, 127, 156, 178
    };
    draw_text_center("⯅", fb, cox[copt], 40, HI_COLOR);
    draw_text_center("⯆", fb, cox[copt], 70, HI_COLOR);
  } else if (copt == 5) {
    draw_text_center("⯅", fb, SCREEN_WIDTH/2, 77, HI_COLOR);
    draw_text_center("⯆", fb, SCREEN_WIDTH/2, 107, HI_COLOR);
  } else
    selbarpos = 130;
#endif

  char tmp[64];
  npf_snprintf(tmp, sizeof(tmp), "%s: %s",
    menu_message(IMENU_RTCSPD),
    menu_message(rtc_speed ? (IMENU_SPD0 + rtc_speed - 1) : IMENU_FRZRTC));
#ifdef COMPACT_INGAME_MENU
  draw_text_center(tmp,fb,120,64,HI_COLOR);
  draw_text_center(menu_message(IMENU_UPDAT_RTC),fb,120,88,HI_COLOR);
#else
  draw_text_center(tmp, fb, SCREEN_WIDTH/2, 92, HI_COLOR);
  draw_text_center(menu_message(IMENU_UPDAT_RTC), fb, SCREEN_WIDTH/2, 130, HI_COLOR);
#endif
}

static inline __attribute__((always_inline)) unsigned cheat_count(void) {
#ifdef RESIDENT_IGM
  uint32_t value;
  xip_rom_copy(&value, (void*)cheat_base_addr, sizeof(value));
  return value & CHEAT_COUNT_MASK;
#else
  return *(uint32_t*)cheat_base_addr & CHEAT_COUNT_MASK;
#endif
}

#ifdef RESIDENT_IGM
static void resident_cheat_header(t_cheathdr *entry, unsigned offset) {
  xip_rom_copy(entry, (const void*)(cheat_base_addr + offset), sizeof(*entry));
}
#endif

void draw_cheats_menu(uint8_t *fb, unsigned framen) {
  unsigned num_cheats = cheat_count();
#ifdef COMPACT_INGAME_MENU
  const unsigned visible=4,line=16,top=28;
  unsigned soff=num_cheats<=4||copt<2?0:copt>=num_cheats-2?num_cheats-4:copt-1;
#else
  const unsigned visible=5,line=20,top=40;
  unsigned soff = (copt <= 2 || num_cheats <= 5)  ? 0 :
                  (copt >= num_cheats - 2)        ? num_cheats - 5 :
                   copt - 2;
#endif

  unsigned off = 4, numdisp = 0;
  for (unsigned i = 0; i < num_cheats && numdisp < visible; i++) {
#ifdef RESIDENT_IGM
    t_cheathdr header;
    resident_cheat_header(&header, off);
    t_cheathdr *e = &header;
    unsigned text_offset = off + sizeof(header);
#else
    t_cheathdr *e = (t_cheathdr*)(((uint8_t*)cheat_base_addr) + off);
#endif
    off += sizeof(t_cheathdr) + e->slen + e->codelen;

    if (i >= soff) {
#ifdef RESIDENT_IGM
      char title[CHEAT_TITLE_BYTES] __attribute__((aligned(4)));
      xip_rom_copy(title, (const void*)(cheat_base_addr + text_offset), e->slen);
#else
      const char *title = (const char*)e->data;
#endif
      draw_text(e->enabled ? "☑" : "☐", fb, 9, top + line * numdisp, HI_COLOR);
      if (copt == i)
        draw_text_ovf_rotate(title, fb, 24, top + line *numdisp, 210, HI_COLOR);
      else
        draw_text_ovf(title, fb, 24, top + line *numdisp, 210, HI_COLOR);
      numdisp++;
    }
  }

  selbarpos = top + line * (copt - soff);
#ifdef COMPACT_INGAME_MENU
  char page[24];npf_snprintf(page,sizeof(page),"%u/%u",copt+1,num_cheats);
  draw_text_center(page,fb,120,92,HI_COLOR);
#endif
}

// Walks over the active cheats, produces a cheat table and updates
// the IRQ hook accordingly.
bool update_cheat_table() {
  unsigned num_cheats = cheat_count();
  unsigned off = 4, numenabled = 0;

  for (unsigned i = 0; i < num_cheats; i++) {
#ifdef RESIDENT_IGM
    t_cheathdr header;
    resident_cheat_header(&header, off);
    t_cheathdr *e = &header;
#else
    t_cheathdr *e = (t_cheathdr*)(((uint8_t*)cheat_base_addr) + off);
#endif
    off += sizeof(t_cheathdr) + e->slen + e->codelen;
    if (e->enabled) {
      numenabled++;
    }
  }

  uint32_t word = num_cheats | (numenabled ? CHEAT_ENABLED_FLAG : 0);
#ifdef RESIDENT_IGM
  xip_rom_copy((void*)cheat_base_addr, &word, sizeof(word));
#else
  *(uint32_t*)cheat_base_addr = word;
#endif
  return numenabled > 0;
}

#ifdef COMPACT_INGAME_MENU
static void draw_icon(uint8_t *fb,unsigned iconn,unsigned x,unsigned y) {
  const char *label=iconn==MEM_ICON?"M+":iconn==MEM_ICON_DISABLED?"M-":iconn==DISK_ICON?"D+":"D-";
  draw_text(label,fb,x,y,HI_COLOR);
}
#else
static void draw_icon(uint8_t *fb, unsigned iconn, unsigned x, unsigned y) {
  for (unsigned i = 0 ; i < 16; i++)
    memory_copy16((uint16_t*)&fb[x + (y + i) * SCREEN_WIDTH], (uint16_t*)&menu_icons[iconn][i][0], 8);
}

#endif

void draw_states_menu(uint8_t *fb, unsigned framen) {
#ifdef COMPACT_INGAME_MENU
  char title[32];
  npf_snprintf(title,sizeof(title),menu_message(state_slot<0?IMENU_SSTATE_PN:IMENU_SSTATE_QN),
               state_slot<0?-state_slot:state_slot+1);
  draw_text_center(title,fb,120,28,HI_COLOR);
  draw_text("<",fb,8,28,HI_COLOR);draw_text(">",fb,224,28,HI_COLOR);
  if(makepers>=0) {
    copt&=1;
    draw_text_center(menu_message(IMENU_MAKEPER),fb,120,52,HI_COLOR);
    draw_text_center(menu_message(IMENU_CANCEL),fb,120,68,HI_COLOR);
  } else {
    bool valid=state_slot<0?diskslot_valid[-state_slot-1]:memslot_valid[state_slot];
    unsigned first=state_slot<0?IMENU_SSTATEP0_SAVE:IMENU_SSTATEQ0_SAVE;
    for(unsigned i=0;i<3;++i)
      draw_text_center(menu_message(first+i),fb,120,52+16*i,i==1&&!valid?SH_COLOR:HI_COLOR);
  }
  selbarpos=52+16*copt;
#else
  char tmp[64];
  int max_state = makepers >= 0 ? 0 : num_mem_savestates;

  for (int o = -2; o <= 2; o++) {
    int sln = state_slot + o;
    if (sln >= max_state || sln < -num_dsk_savestates)
      continue;

    unsigned xpoint = SCREEN_WIDTH / 2 + (o * 40) - 8;
    draw_hline(fb, xpoint - 6, 58, 28, o ? FG_COLOR : HI_COLOR);
    draw_hline(fb, xpoint - 6, 84, 28, o ? FG_COLOR : HI_COLOR);
    draw_vline(fb, xpoint - 7, 58, 28, o ? FG_COLOR : HI_COLOR);
    draw_vline(fb, xpoint +22, 58, 28, o ? FG_COLOR : HI_COLOR);
    unsigned iconn = sln >= 0 ? (memslot_valid[sln] ? MEM_ICON : MEM_ICON_DISABLED) :
                                (diskslot_valid[-sln - 1] ? DISK_ICON : DISK_ICON_DISABLED);

    draw_icon(fb, iconn, xpoint, 64);
  }
  if (state_slot < max_state - 3)
    draw_text("⯈", fb, SCREEN_WIDTH - 20, 64, FG_COLOR);
  if (state_slot >= -num_dsk_savestates + 3)
    draw_text("⯇", fb, 12, 64, FG_COLOR);

  if (state_slot < 0) {
    npf_snprintf(tmp, sizeof(tmp), menu_message(IMENU_SSTATE_PN), -state_slot);
    draw_text_center(tmp,  fb, SCREEN_WIDTH / 2, 34, HI_COLOR);

    if (makepers >= 0) {
      copt = copt & 1;
      draw_text_center(menu_message(IMENU_MAKEPER), fb, SCREEN_WIDTH / 2, 95 + 18*0, HI_COLOR);
      draw_text_center(menu_message(IMENU_CANCEL),  fb, SCREEN_WIDTH / 2, 95 + 18*1, HI_COLOR);
    } else {
      draw_text_center(menu_message(IMENU_SSTATEP0_SAVE),  fb, SCREEN_WIDTH / 2, 95 + 18*0, HI_COLOR);
      draw_text_center(menu_message(IMENU_SSTATEP1_LOAD),  fb, SCREEN_WIDTH / 2, 95 + 18*1,
                       (diskslot_valid[-state_slot - 1] ? HI_COLOR : SH_COLOR));
      draw_text_center(menu_message(IMENU_SSTATEP2_DEL),   fb, SCREEN_WIDTH / 2, 95 + 18*2,
                       (diskslot_valid[-state_slot - 1] ? HI_COLOR : SH_COLOR));
    }
  } else {
    npf_snprintf(tmp, sizeof(tmp), menu_message(IMENU_SSTATE_QN), state_slot + 1);
    draw_text_center(tmp,  fb, SCREEN_WIDTH / 2, 34, HI_COLOR);

    draw_text_center(menu_message(IMENU_SSTATEQ0_SAVE),  fb, SCREEN_WIDTH / 2, 95 + 18*0, HI_COLOR);
    draw_text_center(menu_message(IMENU_SSTATEQ1_LOAD),  fb, SCREEN_WIDTH / 2, 95 + 18*1,
                     (memslot_valid[state_slot] ? HI_COLOR : SH_COLOR));
    draw_text_center(menu_message(IMENU_SSTATEQ2_WRITE), fb, SCREEN_WIDTH / 2, 95 + 18*2,
                     (memslot_valid[state_slot] ? HI_COLOR : SH_COLOR));
  }

  selbarpos = 95 + 18*copt;
#endif
}


enum { MenuMain = 0, MenuReset = 1, MenuSave = 2, MenuSState = 3, MenuRTC = 4, MenuCheats = 5 };
typedef void(*menu_draw_fn)(uint8_t *fb, unsigned framen);
typedef void(*menu_key_fn)(uint16_t keyp);
typedef bool(*menu_action_fn)();
typedef unsigned (*menu_getoptcnt_fn)();

static void checkpoint_rtc() {
  if (!has_rtc_support || !rtcfile_path[0])
    return;
  rtc_state_save(rtcfile_path, get_undef_lr(), rtc_speed_unpack(get_undef_sp()));
  set_undef_lrsp(get_undef_lr(), get_undef_sp());
}

bool action_resume_game() {
  checkpoint_rtc();
  return true;
}

bool action_reset_game() {
  checkpoint_rtc();
#ifndef RESIDENT_IGM
  set_supercard_mode(MAPPED_SDRAM,true,false);
#endif
  scatter_restore_borrowed();
#ifndef RESIDENT_IGM
  set_supercard_mode(MAPPED_SDRAM,true,true);
#endif
  reset_game();
  return false;
}
bool action_reset_fw() {
  checkpoint_rtc();
  reset_fw();
  return false;
}
bool action_reset_fw_nosave() {
  checkpoint_rtc();
  // Skip saving on reboot!
  if (program_sram_dump(NULL, 0))
    reset_fw();    // Go ahead and reboot to flash.

  popup.msg = menu_message(IMENU_MSG_SAVEC);
  return false;
}

bool action_save_menu() {
  // If no file saving pattern has been filled it, saving is disabled
  if (!savefile_pattern[0])
    return false;

  submenu = MenuSave;
  copt = 0;
  return false;
}

bool action_sstate_menu() {
  bool havess = num_mem_savestates || num_dsk_savestates;
  if (havess) {
    if (num_dsk_savestates && !diskst_init) {
      // Check if the files actually exist
      for (unsigned i = 0; i < num_dsk_savestates; i++) {
        char tmp[256];
        npf_snprintf(tmp, sizeof(tmp), "%s.%d.state", savestate_pattern, i + 1);
        diskslot_valid[i] = check_file_exists(tmp);
      }
      diskst_init = true;
    }

    makepers = -1;
    submenu = MenuSState;
    copt = 0;
  }
  return false;
}

bool action_reset_menu() {
  submenu = MenuReset;
  copt = 0;
  return false;
}

bool action_cheats_menu() {
  if (cheat_base_addr) {
    submenu = MenuCheats;
    copt = 0;
  }
  return false;
}

bool action_rtc_menu() {
  if (has_rtc_support) {
    submenu = MenuRTC;
    copt = 0;
  }
  return false;
}

void create_paths(const char *fn) {
  char dirp[256];
  file_dirname(fn, dirp);
  f_mkdir(dirp);
}

static bool save_game_overwrite() {
  // 使用主线的存档覆盖流程，同时保留 RTC 持久化。
  create_paths(savefile_pattern);
  return write_save_sram_safe_overwrite(savefile_pattern);
}

bool action_save_overw() {
  checkpoint_rtc();
  if (save_game_overwrite())
    popup.msg = menu_message(IMENU_MSG_SAVEC);
  else
    popup.msg = menu_message(IMENU_MSG_SAVEERR);
  submenu = MenuMain;
  return false;
}

bool action_save_backup() {
  checkpoint_rtc();
  create_paths(savefile_pattern);     // Just in case it doesn't exist.

  // Write save generating a backup, honoring the backup_count.
  unsigned bc = MAX(savefile_backups, 1);
  if (write_save_sram_rotate(savefile_pattern, bc))
    popup.msg = menu_message(IMENU_MSG_SAVEC);
  else
    popup.msg = menu_message(IMENU_MSG_SAVEERR);

  return false;
}

bool action_save_reset() {
  checkpoint_rtc();
  if (!save_game_overwrite()) {
    popup.msg = menu_message(IMENU_MSG_SAVEERR);
    return false;
  }
  // Do not write any file on reboot (it's done already!)
  program_sram_dump(NULL, 0);
  // Go ahead and reboot to flash.
  reset_fw();
  return false;
}

bool cheat_active_action() {
#ifdef RESIDENT_IGM
  t_cheathdr header;
  unsigned off = 4;
  for (unsigned i = 0; i < copt; ++i) {
    resident_cheat_header(&header, off);
    off += sizeof(header) + header.slen + header.codelen;
  }
  resident_cheat_header(&header, off);
  header.enabled ^= 1;
  xip_rom_copy((void*)(cheat_base_addr + off + offsetof(t_cheathdr, enabled)), &header.enabled, sizeof(header.enabled));
#else
  // We access the ROM-mapped data, need full access to the ROM.
  set_supercard_mode(MAPPED_SDRAM, true, false);

  unsigned off = 4;
  for (unsigned i = 0; i < copt; i++) {
    t_cheathdr *e = (t_cheathdr*)(((uint8_t*)cheat_base_addr) + off);
    off += sizeof(t_cheathdr) + e->slen + e->codelen;
  }

  t_cheathdr *e = (t_cheathdr*)(((uint8_t*)cheat_base_addr) + off);
  e->enabled ^= 1;
#endif

  return false;
}

bool action_menu_back() {
  submenu = MenuMain;
  copt = 0;
  return false;
}

void save_memstate() {
#ifndef RESIDENT_IGM
  set_supercard_mode(MAPPED_SDRAM, true, false);
#endif
  take_mem_snapshot(get_memslot_addr(state_slot));
  memslot_valid[state_slot] = 1;
  popup.msg = menu_message(IMENU_WSAV_OK);
}

// Saves a disk state, capable of "cloning" an in-memory state.
void save_diskstate() {
#ifdef RESIDENT_IGM
  xip_set_mode(6);
#else
  set_supercard_mode(MAPPED_SDRAM, true, true);
#endif

  FIL fd;
  char fn[256];
  npf_snprintf(fn, sizeof(fn), "%s.%d.state", savestate_pattern, -state_slot);
  create_paths(fn);
  if (FR_OK == f_open(&fd, fn, FA_WRITE | FA_CREATE_ALWAYS)) {
    bool success = (makepers >= 0) ? writefd_mem_snapshot_clone(&fd, get_memslot_addr(makepers), sizeof(t_savestate_snapshot))
                                   : writefd_mem_snapshot(&fd);
    if (success) {
      popup.msg = menu_message(IMENU_WSTAF_OK);
      diskslot_valid[-state_slot - 1] = 1;
    } else {
      popup.msg = menu_message(IMENU_WSTAF_ERR);
    }
    f_close(&fd);
  } else {
    popup.msg = menu_message(IMENU_WSTAF_ERR);
  }

  if (makepers >= 0)
    state_slot = makepers;
  makepers = -1;
}

bool state_save() {
  if (makepers >= 0) {
    // Copy the memory slot into this persistent slot.
    if (diskslot_valid[-state_slot - 1]) {
      popup.msg = menu_message(IMENU_ST_OVER);
      popup.callback = save_diskstate;
    }
    else
      save_diskstate();
  } else {
    if (state_slot >= 0) {
      if (memslot_valid[state_slot]) {
        popup.msg = menu_message(IMENU_ST_OVER);
        popup.callback = save_memstate;
      }
      else
        save_memstate();
    } else {
      if (diskslot_valid[-state_slot - 1]) {
        popup.msg = menu_message(IMENU_ST_OVER);
        popup.callback = save_diskstate;
      }
      else
        save_diskstate();
    }
  }
  return false;
}

bool state_load() {
  if (makepers >= 0) {
    state_slot = makepers;     // Switch back to the original slot.
    makepers = -1;
  } else {
    if (state_slot >= 0 && memslot_valid[state_slot]) {
#ifndef RESIDENT_IGM
      set_supercard_mode(MAPPED_SDRAM, true, false);
#endif
      bool success = load_mem_snapshot(get_memslot_addr(state_slot));
      popup.msg = menu_message(success ? IMENU_QLD_OK : IMENU_QLD_ERR);
    }
    else if (state_slot < 0 && diskslot_valid[-state_slot - 1]) {
      FIL fd;
      char fn[256];
      npf_snprintf(fn, sizeof(fn), "%s.%d.state", savestate_pattern, -state_slot);
      if (FR_OK == f_open(&fd, fn, FA_READ)) {
        bool success = readfd_mem_snapshot(&fd);
        popup.msg = menu_message(success ? IMENU_QLD_OK : IMENU_PLD_ERR);
        f_close(&fd);
      }
      else
        popup.msg = menu_message(IMENU_WSTAR_ERR);
    }
  }
  return false;
}

void del_diskstate() {
#ifdef RESIDENT_IGM
  xip_set_mode(6);
#else
  set_supercard_mode(MAPPED_SDRAM, true, true);
#endif
  char tmp[256];
  npf_snprintf(tmp, sizeof(tmp), "%s.%d.state", savestate_pattern, -state_slot);
  f_unlink(tmp);
  diskslot_valid[-state_slot - 1] = 0;
}

// Deletes persistent slots or converts a slot into persistent.
bool state_special() {
  if (makepers < 0) {
    if (state_slot >= 0) {
      if (memslot_valid[state_slot])
        makepers = state_slot;
    } else {
      if (diskslot_valid[-state_slot - 1]) {
        popup.msg = menu_message(IMENU_ST_DEL);
        popup.callback = del_diskstate;
      }
    }
  }
  return false;
}

void sstkey(uint16_t keyp) {
  if (keyp & KEY_BUTTLEFT)
    state_slot--;
  if (keyp & KEY_BUTTRIGHT)
    state_slot++;
  if (keyp & KEY_BUTTL)
    state_slot -= 5;
  if (keyp & KEY_BUTTR)
    state_slot += 5;

  int max_state = (makepers >= 0) ? 0 : num_mem_savestates;

  if (state_slot >= max_state)
    state_slot = max_state - 1;
  else if (state_slot < -num_dsk_savestates)
    state_slot = -num_dsk_savestates;
}

void rtckey(uint16_t keyp) {
  if (copt < 5) {
    uint8_t *rval = (uint8_t*)&rtc_date;
    if (keyp & KEY_BUTTUP)
      rval[copt]++;
    if (keyp & KEY_BUTTDOWN)
      rval[copt]--;

    fixdate(&rtc_date);
  } else if (copt == 5) {
    rtc_speed = ((keyp & KEY_BUTTUP)   ? (rtc_speed + 1) :
                 (keyp & KEY_BUTTDOWN) ? (rtc_speed + MAX_SPEED_OPTS - 1) :
                                          rtc_speed) % MAX_SPEED_OPTS;
  }
}

bool action_write_rtc() {
  if (rtcfile_path[0] && !rtc_state_save(rtcfile_path, date2timestamp(&rtc_date), rtc_speed)) {
    popup.msg = menu_message(IMENU_MSG_SAVEERR);
    return false;
  }
  // Write to the emulated RTC register
  set_undef_lrsp(date2timestamp(&rtc_date), rtc_speed_pack(rtc_speed));

  submenu = MenuMain;
  copt = 0;

  popup.msg = menu_message(IMENU_MSG_RTCWR);

  return false;
}

const menu_action_fn mainacts[] = {
  action_resume_game,
  action_reset_menu,
  action_save_menu,
  action_sstate_menu,
  action_rtc_menu,
  action_cheats_menu,
};
const menu_action_fn resetacts[] = {
  action_reset_game,
  action_reset_fw,
  action_reset_fw_nosave,
  action_menu_back,
};
const menu_action_fn saveacts[] = {
  action_save_overw,
  action_save_backup,
  action_save_reset,
  action_menu_back,
};
const menu_action_fn statesacts[] = {
  state_save,
  state_load,
  state_special,
};
const menu_action_fn rtcacts[] = {
  NULL,
  NULL,
  NULL,
  NULL,
  NULL,
  NULL,
  action_write_rtc,  // Apply RTC time.
};

const menu_action_fn cheatsacts[] = {
  cheat_active_action,
};

unsigned cheats_cnt() {
  return cheat_count();
}

typedef struct {
  const menu_draw_fn draw_fn;          // Draw function
  const menu_action_fn *actions;       // Action callback for A button
  const menu_key_fn key_fn;            // Key press function
  const unsigned opt_count;            // Total option count
  const menu_getoptcnt_fn optcnt_cb;   // Total option count (callback)
  bool vertical;                       // Menu can be vert/hor
} t_menu_def;

const t_menu_def menudata [] = {
  { draw_main_menu,   mainacts,   NULL,   6, NULL,  true },
  { draw_reset_menu,  resetacts,  NULL,   4, NULL,  true },
  { draw_save_menu,   saveacts,   NULL,   4, NULL,  true },
  { draw_states_menu, statesacts, sstkey, 3, NULL,  true },
  { draw_rtc_menu,    rtcacts,    rtckey, 7, NULL, false },
  { draw_cheats_menu, cheatsacts, NULL,   0, cheats_cnt,  true },
};

#ifdef COMPACT_INGAME_MENU
void setup_video_frame() { compact_video_init(); }
void ingame_menu_blocked(uint32_t *use_cheats_hook) {
  uint32_t messages[(COMPACT_MESSAGE_BYTES+3)/4];
  compact_messages_load(messages,ingame_menu_lang);
  setup_video_frame();
  draw_text_center(menu_message(IMENU_SAVING_BLOCKED),NULL,120,72,HI_COLOR);
  REG_DISPCNT=0x1040;
  uint16_t prev=0xFFFF;
  for(;;) {
    while((REG_VCOUNT&~7)!=160);
    uint16_t keys=~REG_KEYINPUT,pressed=keys&~prev;prev=keys;
    if(pressed&(KEY_BUTTA|KEY_BUTTB))break;
    while((REG_VCOUNT&~7)==160);
  }
}
#else
void setup_video_frame() {
  // Setup video mode
  REG_DISPCNT = 0x14C4;   // Mode 4, BG2 + OBJs; reveal after the first frame.
  REG_BGxCNT(2) = 0x80;   // 256 color mode
  REG_BLDCNT = 0x1F40;    // Blending enabled (2nd target = all)
  REG_BLDALPHA = 0x0808;  // 50% alpha
  REG_BGxHOFS(2) = 0;
  REG_BGxVOFS(2) = 0;

  REG_BG2PA = 0x100;
  REG_BG2PD = 0x100;
  REG_BG2PB = 0;
  REG_BG2PC = 0;
  REG_BG2X = 0;
  REG_BG2Y = 0;

  // Setup palettes
  init_logo_palette(&MEM_PALETTE[1]);
  MEM_PALETTE[FG_COLOR] = ingame_menu_palette[0];
  MEM_PALETTE[BG_COLOR] = ingame_menu_palette[1];
  MEM_PALETTE[HI_COLOR] = ingame_menu_palette[2];
  MEM_PALETTE[SH_COLOR] = ingame_menu_palette[3];
  MEM_PALETTE[256 + BL_COLOR] = ingame_menu_palette[4];

  memory_copy16((uint16_t*)&MEM_PALETTE[ICON_PAL], menu_icons_pal, sizeof(menu_icons_pal) >> 1);
  MEM_PALETTE[ICON_PAL] = MEM_PALETTE[BG_COLOR]; // Transparent color to BG color

  // Initialize OAM (to display a selection bar)
  fast_mem_clr_256((uint16_t*)MEM_OAM, 0, 1024);
  // Fill selector object tile with some solid color.
  fast_mem_clr_256((uint16_t*)&MEM_VRAM_OBJS[0], dup16(dup8(BL_COLOR)), 256);
}

void ingame_menu_blocked(uint32_t *use_cheats_hook) {
  setup_video_frame();

  // Display frame 0 (empty)
  REG_DISPCNT = (REG_DISPCNT & ~0x10);

  uint8_t *fb = (uint8_t*)&MEM_VRAM_U8[0xA000];
  fast_mem_clr_256((uint16_t*)fb, dup16(dup8(BG_COLOR)), SCREEN_WIDTH * SCREEN_HEIGHT);
  render_logo((uint16_t*)fb, SCREEN_WIDTH / 2, 20, 2);

  // Render the "no-save" icon in the corner, if the menu is rendered during a save operation.
  const unsigned SAVE_ICON_X = (SCREEN_WIDTH - 64) / 2;
  const unsigned SAVE_ICON_Y = (SCREEN_HEIGHT - 64) / 2;

  for (unsigned i = 0; i < 16; i++) {
    for (unsigned j = 0; j < 16; j++) {
      uint16_t val = menu_icons[SAVE_ICON][i][j];
      for (unsigned k = 0; k < 4; k++)
        for (unsigned l = 0; l < 4; l++)
          *(uint16_t*)&fb[SAVE_ICON_X + SCREEN_WIDTH * (i*4 + l + SAVE_ICON_Y) + (j*4) + k] = dup8(val);
    }
  }

  // Show an user message
  draw_text_center(menu_message(IMENU_SAVING_BLOCKED), fb, SCREEN_WIDTH / 2, SCREEN_HEIGHT - 32, HI_COLOR);

  // Wait for VBlank (with some leeway)
  while ((REG_VCOUNT & ~7) != 160);
  // Display frame 1, just rendered
  REG_DISPCNT = (REG_DISPCNT | 0x10) & ~0x80;

  // Wait for the user to press any button
  uint16_t pk = 0xFFFF;
  while (1) {
    uint16_t k = ~REG_KEYINPUT;
    uint16_t pressed = k & ~pk;
    pk = k;

    // Wait for VBlank (with some leeway)
    while ((REG_VCOUNT & ~7) != 160);

    if (pressed & (KEY_BUTTA | KEY_BUTTB))
      break;
  }
}

#endif


void ingame_menu_loop(uint32_t *use_cheats_hook) {
#ifdef COMPACT_INGAME_MENU
  uint32_t messages[(COMPACT_MESSAGE_BYTES+3)/4];
  compact_messages_load(messages,ingame_menu_lang);
#endif
  setup_video_frame();

  unsigned framen = 0;

  num_mem_savestates = MIN(MAX_MEM_SLOTS, (scratch_size >> 10) / SAVESTATE_SIZE_KB);
  num_dsk_savestates = savestate_pattern[0] ? MAX_DISK_SLOTS : 0;

  // Read RTC values and speed
  timestamp2date(get_undef_lr(), &rtc_date);
  rtc_speed = rtc_speed_unpack(get_undef_sp());

  // Lazy intialization of the SD card, to avoid blocking the menu
  FATFS fs;
  f_mount(&fs, "0:", 0);   // Does not actually mount stuff nor access the card

  uint16_t pk = 0xFFFF;    // Ensure we capture keys completely (avoid bouncing).
  #ifdef RESIDENT_IGM
  // 精简菜单仅按需重绘，完整菜单每轮都要绘制整帧。
  #ifdef COMPACT_INGAME_MENU
  enum { RepeatStart = 10, RepeatFast = 1 };
  #else
  enum { RepeatStart = 6, RepeatFast = 2 };
  #endif
  unsigned repeat_delay = 0, repeat_interval = 0;
  #endif
  copt = 0;
  submenu = 0;
  state_slot = num_mem_savestates ? 0 : -1;
  memset(&popup, 0, sizeof(popup));

  #ifdef COMPACT_INGAME_MENU
  bool redraw=true;
  #endif
  while (1) {
#ifdef COMPACT_INGAME_MENU
    uint8_t *fb=NULL;
    if(redraw) {
    compact_clear();
#else
    // Render a new frame into the back-buffer
    framen ^= 1;
    // Clear the screen & draw logo at the top
    uint8_t *fb = (uint8_t*)&MEM_VRAM_U8[0xA000 * framen];
    fast_mem_clr_256((uint16_t*)fb, dup16(dup8(BG_COLOR)), SCREEN_WIDTH * SCREEN_HEIGHT);
    render_logo((uint16_t*)fb, SCREEN_WIDTH / 2, 20, 2);
#endif
    selbarpos = NOSELBAR;

    // Render the current menu
    menudata[submenu].draw_fn(fb, framen);

    // Render Popup message if available
    if (popup.msg)
      draw_popup(fb);

#ifdef COMPACT_INGAME_MENU
    if(selbarpos<SCREEN_HEIGHT)draw_text(">",fb,2,selbarpos,HI_COLOR);
    REG_DISPCNT=0x1040;
    }
#endif
    // Process input
    uint16_t k = ~REG_KEYINPUT;
    uint16_t pressed = k & ~pk;
    pk = k;
#ifdef RESIDENT_IGM
    // 仅方向键连发，松开、换向或打开弹窗时从头计时。
    unsigned directions = k & (KEY_BUTTUP | KEY_BUTTDOWN | KEY_BUTTLEFT | KEY_BUTTRIGHT);
    if (!directions || popup.msg || (pressed & (KEY_BUTTA | KEY_BUTTB))) {
      repeat_delay = 0;
    } else if (pressed & directions) {
      repeat_delay = RepeatStart;
      repeat_interval = 3;
    } else if (repeat_delay && !--repeat_delay) {
      pressed |= directions;
      repeat_delay = repeat_interval;
      if (repeat_interval > RepeatFast) --repeat_interval;
    }
#endif
#ifdef COMPACT_INGAME_MENU
    redraw=pressed || (submenu==MenuCheats && (k&(KEY_BUTTL|KEY_BUTTR)));
#endif
    if (popup.msg) {
      if (pressed & (KEY_BUTTA | KEY_BUTTB)) {
        void (*cb)() = popup.opt ? popup.callback : NULL;
        memset(&popup, 0, sizeof(popup));

        if ((pressed & KEY_BUTTA) && cb) {
#ifdef RESIDENT_IGM
          xip_set_mode(6);
#else
          set_supercard_mode(MAPPED_SDRAM, true, true);
#endif
          cb();
#ifdef RESIDENT_IGM
          xip_set_mode(0);
#else
          set_supercard_mode(MAPPED_SDRAM, true, false);
#endif
        }
      }
      else if (pressed & (KEY_BUTTLEFT | KEY_BUTTRIGHT))
        popup.opt ^= 1;
    } else {
      if (submenu != 0 && pressed & KEY_BUTTB) {
        submenu = 0;
        copt = 0;
      }
      else if (pressed & KEY_BUTTA) {
        unsigned cbnum = menudata[submenu].opt_count ? copt : 0;

#ifdef RESIDENT_IGM
        xip_set_mode(6);
#else
        set_supercard_mode(MAPPED_SDRAM, true, true);
#endif
        const menu_action_fn cb = menudata[submenu].actions[cbnum];
        bool retn = cb ? cb() : false;
#ifdef RESIDENT_IGM
        xip_set_mode(0);
#else
        set_supercard_mode(MAPPED_SDRAM, true, false);
#endif
        if (retn)
          break;
      }
      else {
        unsigned dec_but = menudata[submenu].vertical ? KEY_BUTTUP   : KEY_BUTTLEFT;
        unsigned inc_but = menudata[submenu].vertical ? KEY_BUTTDOWN : KEY_BUTTRIGHT;
        unsigned opcnt = menudata[submenu].opt_count ?: menudata[submenu].optcnt_cb();
        if (pressed & dec_but) {
          copt = (copt + opcnt - 1) % opcnt;
          franim = 0;
        }
        else if (pressed & inc_but) {
          copt = (copt + 1) % opcnt;
          franim = 0;
        }
        else
          franim += animspd_lut[menu_anim_speed] << 2;
      }

      // Process any input if necessary
      if (menudata[submenu].key_fn)
        menudata[submenu].key_fn(pressed);
    }

    // Wait for VBlank (with some leeway)
    while ((REG_VCOUNT & ~7) != 160);
#ifdef COMPACT_INGAME_MENU
    while((REG_VCOUNT&~7)==160);
#else
    // Update OAM
    for (unsigned i = 0; i < 16; i++) {
      MEM_OAM[i*4+0] = selbarpos | 0x2000 | 0x0400;   // Use 256 entries palette + transparency
      MEM_OAM[i*4+1] = (i*16) | 0x4000;  // Size 16x16
      MEM_OAM[i*4+2] = 512;    // OBJ numbers start at 512 for Mode 4
    }

    // Flip frame
    REG_DISPCNT = (REG_DISPCNT & ~0x90) | (framen << 4);
#endif
  }

  // Unmount the device, ensure everything is in order
#ifdef RESIDENT_IGM
  xip_set_mode(6);
#else
  set_supercard_mode(MAPPED_SDRAM, true, true);
#endif
  f_unmount("0:");
#ifdef RESIDENT_IGM
  xip_set_mode(0);
#else
  set_supercard_mode(MAPPED_SDRAM, true, false);
#endif

  if (cheat_base_addr)
#ifdef RESIDENT_IGM
  {
    uint32_t enabled = update_cheat_table();
    xip_rom_copy(use_cheats_hook, &enabled, sizeof(enabled));
  }
#else
    *use_cheats_hook = update_cheat_table();
#endif
}

