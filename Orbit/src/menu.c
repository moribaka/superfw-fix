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

#include "compiler.h"
#include "gbahw.h"
#include "patchengine.h"
#include "hackpatch.h"
#include "rtc_state.h"
#include "rtc_custom.h"

#pragma GCC optimize ("Os")
#include "fatfs/ff.h"
#include "common.h"
#include "settings.h"
#include "util.h"
#include "utf_util.h"
#include "fonts/font_render.h"
#include "nanoprintf.h"
#include "messages.h"
#include "save.h"
#include "cheats.h"
#include "ingame.h"
#include "menu_layout.h"
#include "menu_overlay_profile.h"
#include "emu.h"
#include "recent.h"
#include "flash_mgr.h"
#include "flash.h"
#include "sha256.h"
#include "supercard_driver.h"

#include "res/icons.h"
#ifdef SUPERCHIS_IO
#define XMB_LOGO_FROM_SKIN
#endif
#include "res/logo.h"

extern t_card_info sd_info;
extern bool fastew;
extern bool slowsd;

enum {
  MENUTAB_RECENT,        // Browses recently loaded ROMs (can be disabled / hidden)
  MENUTAB_ROMBROWSE,     // Browses ROMs and launches games.
  #ifdef SUPPORT_NORGAMES
  MENUTAB_NORBROWSE,     // Browses Flash games and launches them.
  #endif
  MENUTAB_SETTINGS,      // General settings / defaults
  MENUTAB_UILANG,        // UI / Language settings
  MENUTAB_TOOLS,         // Tools (advaned menu)
  MENUTAB_INFO,          // Info / About / Updater?
  MENUTAB_MAX,
  #ifdef SUPERCHIS_IO
  MENUTAB_SYS = MENUTAB_MAX,  // 顶层入口，标题和内容不占用原有语言表。
  #endif
};

#define ANIM_INITIAL_WAIT     128    // Intial wait (in anim cycles)

#define KEY_REPEAT_INITIAL    384    // Initial wait for key repeat
#define KEY_REPEAT_MID        160    // Next key presses
#define KEY_REPEAT_FAST        96    // End speed
#define KEY_REPEAT_CNT1         5

enum {
  POPUP_NONE,
  POPUP_GBA_LOAD,              // Load a GBA ROM
  POPUP_SAVFILE,               // Load/Store a SAV file
  POPUP_FWFLASH,               // Flash a new firmware image
  POPUP_FILE_MGR,              // Write ROM to flash, delete, hide/unhide...
#ifdef SUPPORT_NORGAMES
  POPUP_GBA_NORWRITE,          // Write a GBA ROM to NOR
  POPUP_GBA_NORLOAD,           // Launch a NOR game
#endif
};

#ifdef SUPERCHIS_IO
#define BROWSER_ROWS 6
#define RECENT_ROWS 6
#define NORGAMES_ROWS 6
#else
#define BROWSER_ROWS                 8
#define RECENT_ROWS                  9
#define NORGAMES_ROWS                8

#endif

// First entries reserved for the logo palette.
#define FG_COLOR         16
#define BG_COLOR         17
#define FT_COLOR         18
#define HI_COLOR         19
enum { IGM_PAL_FG = ING_PALETTE_BASE, IGM_PAL_BG, IGM_PAL_HI, IGM_PAL_SH, IGM_PAL_BL };
#define SEL_COLOR       255

#define FLASH_UNLOCK_KEYS      (KEY_BUTTDOWN|KEY_BUTTB|KEY_BUTTSTA)
#define FLASH_GO_KEYS          (KEY_BUTTUP|KEY_BUTTL|KEY_BUTTR)

enum {
  UiSetTheme = 0,
  UiSetLang  = 1,
  UiSetRect  = 2,
  UiSetASpd  = 3,
  UiSetHid   = 4,
  UiSetSave  = 5,
  UiSetMAX   = 5,
};

enum {
  ToolsSDRAMTest = 0,
  ToolsSRAMTest,
  ToolsBatteryTest,
  ToolsSDBench,
  ToolsFlashBak,
  #ifdef SUPPORT_NORGAMES
  ToolsFlashClr,
  #endif
  ToolsMAX,
};

enum {
  SettTitle1 = 0,
  SettHotkey,
  SettBootType,
  SettFastSD,
  #ifdef SUPPORT_NORGAMES
  SettVerifyNOR,
  SettSlowNOR,
  #endif
  SettFastEWRAM,
  SettSaveLoc,
  #ifdef SUPPORT_NORGAMES
  SettSaveLocNOR,
  #endif
  SettSaveBkp,
  SettStateLoc,
  SettCheatEn,
  SettTitle2,
  DefsPatchEng,
  DefsGamMenu,
  DefsRTCEnb,
  DefsRTCVal,
  DefsRTCSpeed,
  DefsLoadPol,
  DefsSavePol,
  DefsPrefDS,
  SettSave,
  SettMAX
};

enum {
  DefsSave     = 4,
  DefsMAX      = 4,
};

enum {
  GbaLoadPopInfo  = 0,
  GbaLoadPopLoadS = 1,
  GbaLoadPopPatch = 2,
  GbaLoadCNT      = 3,

  GbaNorWrPatch   = 1,
  GbaNorWrCNT     = 2,

  GbaNorLoad      = 1,
  GbaNorLoadCNT   = 2,
};

#ifdef SUPERCHIS_IO
enum {
  XmbGameActions,
  XmbGameDetails,
  XmbGameLoading,
  XmbGamePatching,
};

enum {
  XmbGameStart,
  XmbGameShowDetails,
  XmbGameShowLoading,
  XmbGameShowPatching,
};

static unsigned xmb_game_page, xmb_game_action;
static bool xmb_game_value_open;
static unsigned xmb_game_value;

static void xmb_game_open(void) {
  xmb_game_page = XmbGameActions;
  xmb_game_action = XmbGameStart;
  xmb_game_value_open = false;
}
#endif

static inline unsigned game_option_value(unsigned cycle_value) {
  #ifdef SUPERCHIS_IO
  if (xmb_game_value_open) return xmb_game_value;
  #endif
  return cycle_value;
}

enum {
  GBAInfoCNT   = 1,
  GBALoadButt  = 0,

  GBALdSetCNT    = 5,
  GBALdSetLoadP  = 0,
  GBALdSetSaveP  = 1,
  GBALdSetRTC    = 2,
  GBALdSetCheats = 3,
  GBALdRemember  = 4,

  GBAPatchCNT  = 5,
  GBALoadPatch = 0,
  GBASavePatch = 1,
  GBAInGameMen = 2,
  GBARTCPatch  = 3,
  GBAPatchGen  = 4,
};

enum {
  SaveWrite  = 0,
  SavLoad    = 1,
  SavClear   = 2,
  SavQuit    = 3,
  SavMAX     = 3,
};

enum {
  FlashingReady    = 0,
  FlashingLoading  = 1,
  FlashingChecking = 2,
  FlashingErasing  = 3,
  FlashingWriting  = 4,
};

enum {
  FiMgrDelete,
  FiMgrHide,
#ifdef SUPPORT_NORGAMES
  FiMgrWriteNOR,
#endif
  FiMgrCNT
};

typedef struct {
  // ROM information
  char romfn[MAX_FN_LEN];             // File to load/write
  uint32_t romfs;                     // File ROM size
  char gcode[5];                      // ASCII sanitized game code.
  t_rom_header romh;                  // ROM header (for info purposes)
  // Patching info
  t_patch patches_datab;              // Loaded patches (from DB)
  t_patch patches_cache;              // Loaded patches (from patch engine's cache)
  t_patch patches_hack;
  bool patches_datab_found;           // Whether we had a patch match in the database
  bool patches_cache_found;           // Same but for the patch cache
  bool patches_hack_found;
  // Patching configuration
  t_patch_policy patch_type;          // Patching type
  bool use_dsaving;                   // Whether we use direct-saving mode
  bool ingame_menu_enabled;           // Enable the in-game menu.
  bool rtc_patch_enabled;             // Patch for RTC workarounds.
} t_load_gba_info;

typedef struct {
  // Save read/write policies and info
  t_sram_load_policy sram_load_type;  // SRAM loading policy
  t_sram_save_policy sram_save_type;  // SRAM auto-saving policy
  char savefn[MAX_FN_LEN];            // Save file path.
  bool savefile_found;                // Whether there's a .sav file.
  // RTC config
  uint32_t rtcval;                    // Initial RTC value.
  uint32_t rtcspeed;
  // Cheats policy
  bool use_cheats;                    // Whether we want to load cheats to use them.
  bool cheats_found;                  // Whether there's a cheats file (not parsed tho!)
  unsigned cheats_size;               // Size of the cheat buffer
  unsigned cheats_error;              // Import failure; never expose a partial code list.
  char cheatsfn[MAX_FN_LEN];          // Cheats file path.
} t_load_gba_lcfg;

typedef void (*t_mrender_fn)(volatile uint8_t *frame);
typedef void (*t_mkeyupd_fn)(unsigned newkeys);

// Info and state for the menu tab
static struct {
  uint8_t menu_tab;

  unsigned anim_state;            // Animation (text rotation) status.

  // Recent ROMs state
  struct {
    int selector;                 // Pointed file offset
    int seloff;                   // Entry at the top of the list
    int maxentries;               // Total file/dir count in current dir
  } recent;

  // ROM browser state
  struct {
    char cpath[MAX_FN_LEN];       // Current path
    int selector;                 // Pointed file offset
    int seloff;                   // Entry at the top of the list
    int filecount;                // Total file/dir count in current dir (unfiltered)
    int dispentries;              // Maximum number of visible entries (filtered)
    uint16_t selhist[16];         // History of directory offsets
  } browser;

  // Flash ROM browser state
  struct {
    int selector;                 // Pointed file offset
    int seloff;                   // Entry at the top of the list
    uint8_t maxentries;           // Total file/dir count in current dir
    uint8_t usedblks, freeblks;   // NOR usage info
  } fbrowser;

  // UI settings
  struct {
    int selector;                 // Pointed option
  } uiset;

  // Main settings
  struct {
    int selector;                 // Pointed option
  } set;

  // Tools menu
  struct {
    int selector;                 // Render panel
  } tools;

  // Info/About menu
  struct {
    int selector;                 // Render panel
    char tstr[64];                // Temp message render
  } info;
} smenu;

// Same but for popups.
static struct {
  const char *alert_msg;          // Extra pop-up message

  uint8_t pop_num;                // Current pop-up in display
  char submenu;                   // Which submenu tab we are in (if any)
  char selector;                  // Option selector (if any)
  unsigned anim;                  // Animation state

  // Pop up message (for whatever action). Allows returning to previous popup.
  struct {
    const char *message;
    const char *default_button;
    const char *confirm_button;
    void (*callback)(bool confirm);       // Function to call on "confirm".
    uint8_t option;                       // Selected button
    bool clear_popup_ok;                  // Whether any pop up must be cleared.
  } qpop;

  // RTC time set pop up, a bit special.
  struct {
    t_dec_date val;
    int selector;
    void (*callback)();                   // Function to call on "save"
  } rtcpop;

  union {
    // GBA launch ROM pop up menu
    struct {
      t_load_gba_info i;                  // ROM/Patch info and patch policy.
      t_load_gba_lcfg l;                  // ROM loading info and settings;
    } load;

    // Write GBA game to NOR memory
    struct {
      t_load_gba_info i;                  // ROM/Patch info and patch policy.
    } norwr;
    // Launch GBA game from NOR memory
    struct {
      t_load_gba_lcfg l;                  // ROM loading info and settings;
      const t_flash_game_entry *e;        // NOR game entry on RAM
    } norld;

    // Save file menu (.sav files)
    struct {
      char savfn[MAX_FN_LEN];             // SAV file to load/store/mangle
    } savopt;
    // Update menu (for .fw files)
    struct {
      char fn[MAX_FN_LEN];                // FW file to load and flash
      bool issfw;                         // The firmware is a superFW image.
      uint32_t superfw_ver;               // Reported FW version.
      uint32_t fw_size;                   // Size in bytes reported by stat.
      unsigned curr_state;                // Flashing FSM state.
    } update;

    // Not really a pop up, but used as "popup" data for menu questions.
    struct {
      char fn[MAX_FN_LEN];
      unsigned fs;
    } pdb_ld;
  } p;
} spop;

typedef struct {
  uint32_t filesize;
  uint16_t isdir;
  uint16_t attr;
  char fname[MAX_FN_LEN];
  uint16_t sortname[MAX_FN_LEN];       // Pre-decoded and sort-friendly name.
} t_centry;
_Static_assert (sizeof(t_centry) % 4 == 0, "t_centry must be word-friendly");

// Pointer to SDRAM, where we place some data:
//  - Scratch area 2MiB (for FW updates)
//  - File list order (~64KiB)
//  - File list filtered (~64KiB)
//  - Browser file information (~13MB)
//  - Recently played ROMs table (~64KiB)
//  - Font data (placed by the bootloader at the 15..16MB range)
// At the end of the SDRAM, ro-data can be loaded by the loader.
#define scratch_mem_size (2*1024*1024)
typedef struct {
  uint8_t scratch[scratch_mem_size];
  t_centry *fileorder[BROWSER_MAXFN_CNT];
  t_centry *filefilter[BROWSER_MAXFN_CNT];
  t_centry fentries[BROWSER_MAXFN_CNT];
  t_rentry rentries[RECENT_MAXFN_CNT];
  t_reg_entry_max nordata;
} t_sdram_state;

_Static_assert (sizeof(t_sdram_state) <= 14.5*1024*1024, "scratch SDRAM doesn't exceed 14.5MB");

t_sdram_state *sdr_state = (t_sdram_state*)0x08000000;
uint8_t *hiscratch = (uint8_t*)ROM_HISCRATCH_U8;

typedef struct {
  uint16_t x, y;
  uint16_t tn;
} t_oamobj;

static bool enable_flashing = false;
static unsigned framen = 0;
#ifdef SUPERCHIS_IO
static int xmb_page_x;
#endif
static unsigned objnum = 0;
static t_oamobj fobjs[64];

unsigned lang_lookup(uint16_t code) {
  for (unsigned i = 0; i < LANG_COUNT; i++)
    if (lang_codes[i] == code)
      return i;

  return 0;  // Fallback to default (english)
}

inline uint16_t curr_pressed_keys() {
  return REG_KEYINPUT ^ 0x3FF;
}

uint16_t lang_getcode() {
  return lang_codes[lang_id];
}

inline bool isascii(char code) {
  // Abuse signed :D
  return code >= 32;
}

// Uses the FAT attribute and also the unix filename convention.
static inline bool ishidden(const t_centry *e) {
  return (e->attr & AM_HID) || e->fname[0] == '.';
}

bool is_superfw(const t_rom_header *h) {
  return !memcmp(&h->data[SUPERFW_COMMENT_DOFFSET], "SUPERFW~DAVIDGF", 16);
}

static int strcmp16(const uint16_t *a, const uint16_t *b) {
  while (*a && *a == *b) {
    a++;
    b++;
  }
  return *a - *b;
}

#ifdef SUPERCHIS_IO
IWRAM_CODE
#endif
NOINLINE int filesort(const void *a, const void *b) {
  const t_centry *ca = *(t_centry**)a;
  const t_centry *cb = *(t_centry**)b;

  // Directories some up first.
  if (ca->isdir != cb->isdir)
    return cb->isdir - ca->isdir;

  // Other files are string-ordered
  return strcmp16(ca->sortname, cb->sortname);
}

NOINLINE int romsort(const void *a, const void *b) {
  const t_flash_game_entry *ca = (t_flash_game_entry*)a;
  const t_flash_game_entry *cb = (t_flash_game_entry*)b;

  return strcasecmp(&ca->game_name[ca->bnoffset], &cb->game_name[cb->bnoffset]);
}

static void loadrom_progress(unsigned done, unsigned total) {
  // Draws and flips the buffer, do not care about vsync here
  volatile uint8_t *frame = &MEM_VRAM_U8[0xA000*framen];

  // Render the full background to a solid color
  dma_memset16(&frame[0], dup8(BG_COLOR), SCREEN_WIDTH*SCREEN_HEIGHT/2);

  // Render a simple progress bar
  unsigned prog = done * 200 / total;
  for (unsigned i = 76; i < 84; i++)
    dma_memset16(&frame[SCREEN_WIDTH * i + 20], dup8(FG_COLOR), prog/2);

  dma_memset16(MEM_OAM, 0, 256);  // Clear icons

  REG_DISPCNT = (REG_DISPCNT & ~0x10) | (framen << 4);
  framen ^= 1;
}

static bool loadrom_progress_abort(unsigned done, unsigned total) {
  loadrom_progress(done, total);

  // Capture A/B buttons to abort the progress
  return ((~REG_KEYINPUT) & KEY_BUTTSTA);
}


typedef struct {
  t_patch_builder builder;
  FIL file;
  uint32_t transfer[512 / 4];
  unsigned base, chunk, total;
} t_patch_scan_workspace;

// The UI runs one scan at a time. Large state belongs to an explicit workspace,
// not nested call frames. Byte-addressable control/file state lives in IWRAM;
// ROM input, cross-chunk data and match lists live in the SDRAM scan arena.
#ifdef __GBA__
static t_patch_scan_workspace patch_scan_workspace;
#else
static t_patch_scan_workspace patch_scan_workspace;
#endif

static void patch_scan_progress(unsigned progress) {
  const t_patch_scan_workspace *work = &patch_scan_workspace;
  unsigned done = work->base * 2 + work->chunk + progress * 4;
  loadrom_progress(done >> 8, work->total >> 7);
}

static bool build_patches_progress(const char *fn, unsigned fs, bool enhanced,
                                   t_patch *patch) {
  t_patch_scan_workspace *work = &patch_scan_workspace;
  FRESULT res = f_open(&work->file, fn, FA_READ);
  if (res != FR_OK)
    return false;

  if (!fs || f_size(&work->file) != fs) {
    f_close(&work->file);
    return false;
  }

  patchengine_init(&work->builder, fs);
  work->builder.enhanced_waitcnt = enhanced;
  work->total = fs;
  const unsigned max_hiscratch = ROM_SCAN_BUFFER_SIZE;

  for (unsigned i = 0; i < fs; i += max_hiscratch) {
    work->base = i;
    work->chunk = MIN(max_hiscratch, fs - i);
    for (unsigned j = 0; j < work->chunk; j += sizeof(work->transfer)) {
      UINT rdbytes;
      UINT requested = MIN(sizeof(work->transfer), work->chunk - j);
      if (requested < sizeof(work->transfer))
        memset(work->transfer, 0, sizeof(work->transfer));
      if (FR_OK != f_read(&work->file, work->transfer, requested, &rdbytes) || rdbytes != requested) {
        f_close(&work->file);
        return false;
      }
      set_supercard_mode(MAPPED_SDRAM, true, false);
      dma_memcpy32(&hiscratch[j], work->transfer, (rdbytes + 3)/4);
      set_supercard_mode(MAPPED_SDRAM, true, true);
      if (!(j & 0xFFFF))
        loadrom_progress((i*2 + j) >> 8, fs >> 7);
    }
    // Process patches. Adds them to the existing patchset.
    set_supercard_mode(MAPPED_SDRAM, true, false);
    bool success = patchengine_process_rom((uint32_t*)hiscratch, work->chunk, &work->builder, patch_scan_progress);
    set_supercard_mode(MAPPED_SDRAM, true, true);
    if (!success) {
      f_close(&work->file);
      return false;
    }
  }

  if (f_close(&work->file) != FR_OK)
    return false;
  set_supercard_mode(MAPPED_SDRAM, true, false);
  patchengine_finalize(&work->builder);
  set_supercard_mode(MAPPED_SDRAM, true, true);
  *patch = work->builder.p;

  WRITE_LOG("Patch engine done. Found wcnt: %d save: %d (save mode: %d) irqh: %d rtc: %d",
            patch->wcnt_ops, patch->save_ops, patch->save_mode, patch->irqh_ops, patch->rtc_ops);

  return true;
}

bool generate_patches_progress(const char *fn, unsigned fs) {
  t_patch patch;
  return build_patches_progress(fn, fs, false, &patch) && write_patches_cache(fn, &patch);
}

static bool load_hack_database(t_load_gba_info *info) {
  info->patches_hack_found = false;
  uint8_t hash[32];
  sha256sum((const uint8_t*)&info->romh, sizeof(info->romh), hash);
  uint32_t identity, offsets[32];
  unsigned count;
  memcpy(&identity, hash, sizeof(identity));
  uint32_t primary_identity = identity;
  unsigned branch = 0;
  do {
    set_supercard_mode(MAPPED_SDRAM, true, false);
    bool found = hackpatch_db_samples((const uint8_t*)ROM_HACKDB_U8, info->romfs | branch,
                                      identity, offsets, &count);
    set_supercard_mode(MAPPED_SDRAM, true, true);
    if (!found) {
      if (!branch)
        return false;
      break;
    }
    if (count && !hackpatch_quick_id(info->romfn, (const uint8_t*)&info->romh,
                                    offsets, count, &identity))
      return false;
    if (!branch)
      primary_identity = identity;
    // 仅已登记的碰撞分组读取自己的新采样；其它版本沿用原身份及原采样。
    branch ^= HACKPATCH_BRANCH_SIZE_BIT;
  } while (branch);
  set_supercard_mode(MAPPED_SDRAM, true, false);
  for (;;) {
    info->patches_hack_found = hackpatch_db_lookup((const uint8_t*)ROM_HACKDB_U8,
                                                 info->romfs, identity, &info->patches_hack);
    if (info->patches_hack_found || identity == primary_identity)
      break;
    // 新分支未登记的版本继续沿用原索引；不改变已有原件的补丁映射。
    identity = primary_identity;
  }
  set_supercard_mode(MAPPED_SDRAM, true, true);
  return info->patches_hack_found;
}

static bool load_hack_record(t_load_gba_info *info) {
  if (info->patch_type != PatchHack)
    return false;
  if (info->patches_hack_found)
    return true;
  return load_hack_database(info);
}

static void fallback_hack_to_database(t_load_gba_info *info) {
  if (info->patch_type != PatchHack || info->patches_hack_found || info->patches_datab_found)
    return;
  info->patch_type = PatchNone;
}

static t_patch_policy next_patch_policy(t_patch_policy policy, bool forward) {
  do {
    policy = (policy + (forward ? 1 : PatchOptCNT - 1)) % PatchOptCNT;
  } while (policy == PatchAuto);
  return policy;
}

bool dump_flashmem_backup() {
  f_mkdir(SUPERFW_DIR);

  // Use a different file name to ensure we do not overwrite firmwares by
  // accident. This adds some minimal overhead.
  SHA256_State st;
  sha256_init(&st);

  FIL fd;
  FRESULT res = f_open(&fd, FLASHBACKUPTMP_FILEPATH, FA_WRITE | FA_CREATE_ALWAYS);
  if (res != FR_OK)
    return false;

  const unsigned fsize = flashinfo.size ? flashinfo.size : FW_MAX_SIZE_KB*1024;
  for (unsigned i = 0; i < fsize; i += 4*1024) {
    const uint8_t *faddr = (uint8_t*)(ROM_FLASHFIRMW_ADDR + i);

    uint32_t tmp[4096/4];
    set_supercard_mode(MAPPED_FIRMWARE, true, false);
    dma_memcpy32(tmp, faddr, 1024);
    set_supercard_mode(MAPPED_SDRAM, true, true);

    sha256_transform(&st, tmp, sizeof(tmp));

    UINT wrbytes;
    if (FR_OK != f_write(&fd, tmp, sizeof(tmp), &wrbytes) || wrbytes != sizeof(tmp)) {
      f_close(&fd);
      return false;
    }

    loadrom_progress(i >> 10, fsize >> 10);
  }

  f_close(&fd);

  // Calculate the final hash, use a hash prefix as the filename.
  uint8_t h256[32];
  sha256_finalize(&st, h256);

  char finalfn[64];
  npf_snprintf(finalfn, sizeof(finalfn), FLASHBACKUP_FILEPTRN,
               h256[0], h256[1], h256[2], h256[3]);
  f_rename(FLASHBACKUPTMP_FILEPATH, finalfn);

  return true;
}

void patch_gen_callback(bool confirm);

void sram_battery_test_callback(bool confirm) {
  if (confirm) {
    // Fill SRAM with some pseudorandom data to test later.
    sram_pseudo_fill();
    // Program a check on the next reboot!
    program_sram_check();

    spop.alert_msg = msgs[lang_id][MSG_SRAMTST_RDY];
  }
}


static const t_patch * get_game_patch(const t_load_gba_info *info) {
  // Hack 模式优先使用加强记录，回退原数据库时保留用户选择。
  if (info->patch_type == PatchHack)
    return info->patches_hack_found ? &info->patches_hack :
           info->patches_datab_found ? &info->patches_datab : NULL;
  return info->patch_type == PatchDatabase && info->patches_datab_found ? &info->patches_datab :
         info->patch_type == PatchEngine   && info->patches_cache_found ? &info->patches_cache : NULL;
}

bool ingame_menu_avail_sdram(const t_load_gba_info *info) {
  const t_patch *p = get_game_patch(info);
  unsigned image_size = patch_rom_size(info->romfs, p, info->rtc_patch_enabled);
  unsigned cheats = spop.p.load.l.use_cheats ? spop.p.load.l.cheats_size : 0;
#ifdef HACK_ENHANCED_2
  unsigned ds_size = info->use_dsaving ? DIRSAVE_REQ_SPACE : 0;
  unsigned required = ROUND_UP2(resident_menu_required(true, cheats) + ds_size, 1024);
  unsigned romrsize = MAX(image_size, ROUND_UP2(info->romfs, 1024) + (info->romfs < MAX_GBA_ROM_SIZE ? 1024 : 0));
  if (romrsize + required > MAX_GBA_ROM_SIZE &&
      (!p || p->hole_size < required || p->hole_addr + p->hole_size > MAX_GBA_ROM_SIZE) &&
      (ds_size || !menu_layout_available(p, cheats))) return false;
#else
  // Necessary size to load the IGM (+fonts +cheats)
  unsigned igm_reqsz = ROUND_UP2(ingame_menu_payload.menu_rsize + font_block_size() + cheats, 1024);
  bool compact = false;

  // If the ROM is too big, must use some hole to load the menu.
  if (image_size > MAX_GBA_ROM_SIZE - igm_reqsz) {
    if (p && !cheats && p->hole_size < igm_reqsz)
      igm_reqsz = ROUND_UP2(ingame_menu_payload.menu_rsize + font_menu_subset_size(lang_id), 1024);
    if (image_size > MAX_GBA_ROM_SIZE-igm_reqsz && (!p || p->hole_size < igm_reqsz)) {
      igm_reqsz=ROUND_UP2(ingame_menu_compact_payload.menu_rsize+(cheats?font_block_size():font_menu_compact_size(lang_id))+cheats,1024);
      compact = true;
    }
    igm_reqsz-=ingame_menu_body_savings(compact) & ~1023u;
    // Discard holes that are too small, or not well formed.
    if (image_size > MAX_GBA_ROM_SIZE-igm_reqsz &&
        (!p || p->hole_size < igm_reqsz || p->hole_addr + p->hole_size > info->romfs) &&
        !menu_layout_available(p,cheats)) return false;   // Too big to fit the menu!
  }
#endif

  // Check if the patches exist and have proper IRQ support.
  return patch_igm_supported(p, false);
}

bool ingame_menu_avail_flash(const t_load_gba_info *info) {
  const t_patch *p = get_game_patch(info);
  unsigned image_size = patch_nor_rom_size(info->romfs, p, info->rtc_patch_enabled, true, false);
  bool native_bridge = p && patch_nor_bridge_required(p);

  // Checks if the ROM is small enough so the last 4MiB block can be remapped.
  if (image_size > MAX_GBA_ROM_SIZE - NOR_BLOCK_SIZE || native_bridge) {
    // Otherwise find a gap to flash on NOR our tiny payload
    if ((!p || p->hole_size < DIRSAVE_REQ_SPACE + (native_bridge ? 2*1024 : 0) || p->hole_addr + p->hole_size > image_size) &&
        (!p || (!menu_layout_get(p->menu_layout)&&!menu_overlay_profile_get(p->menu_layout))))
      return false;   // Too big to fit!
  }

  // Check if the patches exist and have proper IRQ support.
  return patch_igm_supported(p, true);
}

static bool dirsav_mode_supported(const t_patch *patch) {
  // 带自有 SRAM 写入函数的记录即使为菜单登记了空位，也继续使用 SRAM。
  return patch && patch->menu_layout != PATCH_RESIDENT_MENU_SRAM_ONLY &&
         supports_directsave(patch->save_mode);
}

// Calculates whether DirectSaving can be used given some information.
bool dirsav_avail_sdram(const t_load_gba_info *info) {
  const t_patch *p = get_game_patch(info);
  unsigned image_size = patch_rom_size(info->romfs, p, info->rtc_patch_enabled);
  if(p && p->menu_layout && info->ingame_menu_enabled) {
    unsigned required=ingame_menu_payload.menu_rsize+font_menu_subset_size(lang_id)+DIRSAVE_REQ_SPACE;
    if(image_size>MAX_GBA_ROM_SIZE-required && p->hole_size<required)
      return false;
  }

  // Check if there's enough space for it! (Placing it at the end).
  if (image_size > MAX_GBA_ROM_SIZE - DIRSAVE_REQ_SPACE) {
    if (!p || p->hole_size < DIRSAVE_REQ_SPACE || p->hole_addr + p->hole_size > info->romfs)
      return false;   // Too big to fit!
  }

  return dirsav_mode_supported(p);
}

bool dirsav_avail_flash(const t_load_gba_info *info) {
  const t_patch *p = get_game_patch(info);
  unsigned image_size = patch_nor_rom_size(info->romfs, p, info->rtc_patch_enabled, info->ingame_menu_enabled, true);

  // Checks if the ROM is small enough so the last 4MiB block can be remapped.
  if (image_size > MAX_GBA_ROM_SIZE - NOR_BLOCK_SIZE) {
    // Otherwise find a gap to flash on NOR our tiny payload
    if (!p || p->hole_size < DIRSAVE_REQ_SPACE || p->hole_addr + p->hole_size > image_size)
      return false;   // Too big to fit!
  }

  return dirsav_mode_supported(p);
}

bool rtcemu_avail(const t_load_gba_info *info) {
  const t_patch *p = get_game_patch(info);
  return patch_rtc_supported(p);
}

static bool prepare_selected_hack_patches(t_load_gba_info *info, bool load_sdram) {
  if (info->patch_type != PatchHack)
    return true;
  if (!load_hack_record(info)) {
    fallback_hack_to_database(info);
    if (info->patches_datab_found || info->patch_type == PatchNone)
      return true;
    spop.alert_msg = msgs[lang_id][MSG_HACKPATCH_FAIL];
    return false;
  }
  info->use_dsaving &= load_sdram ? dirsav_avail_sdram(info) : dirsav_avail_flash(info);
  info->ingame_menu_enabled &= load_sdram ? ingame_menu_avail_sdram(info) : ingame_menu_avail_flash(info);
  info->rtc_patch_enabled &= rtcemu_avail(info);
  return true;
}

static bool prepare_gba_info(
  t_load_gba_info *info, const t_rom_load_settings *st,
  const char *fn, uint32_t fs,
  bool load_sdram
) {
  // Pre-load ROM header
  if (preload_gba_rom(fn, fs, &info->romh))
    return false;

  // Fill/copy ROM info.
  if (fn != info->romfn)
    strcpy(info->romfn, fn);
  info->romfs = fs;
  info->patches_hack_found = false;
  info->patch_type = st->patch_policy;

  // Sanitize the game code for display
  for (unsigned i = 0; i < 4; i++)
    info->gcode[i] = isascii(info->romh.gcode[i]) ? info->romh.gcode[i] : 0x1A;
  info->gcode[4] = 0;

  // Look up patches, have them handy.
  uint8_t gamecode[5] = {
    info->romh.gcode[0], info->romh.gcode[1],
    info->romh.gcode[2], info->romh.gcode[3],
    info->romh.version
  };
  set_supercard_mode(MAPPED_SDRAM, true, false);
  info->patches_datab_found = patchmem_lookup(gamecode, (uint8_t*)ROM_PATCHDB_U8, &info->patches_datab);
  set_supercard_mode(MAPPED_SDRAM, true, true);

  if (!info->patches_datab_found)
    WRITE_LOG("No patches in PatchDB found for '%s' with gamecode %c%c%c%c-%d",
              fn, gamecode[0], gamecode[1], gamecode[2], gamecode[3], (int)gamecode[4]);

  // Attempt to load any existing patch and check also the PE cache dir.
  info->patches_cache_found = load_rom_patches(fn, &info->patches_cache);
  if (!info->patches_cache_found) {
    WRITE_LOG("No patch file found for '%s'", fn);
    info->patches_cache_found = load_cached_patches(fn, &info->patches_cache);
    if (!info->patches_cache_found)
      WRITE_LOG("No patch file found in patches cache dir for '%s'", fn);
  }
  // Legacy .patch files remain supported, but only an exact sampled database
  // record may opt into a firmware-owned scatter layout.
  if (info->patches_cache_found) info->patches_cache.menu_layout = 0;

  // If PatchAuto is selected, resolve it. Downgrade if not found.
  if (st->patch_policy == PatchAuto) {
    if (info->patches_cache_found)
      info->patch_type = PatchEngine;      // Try existing patches
    else if (info->patches_datab_found)
      info->patch_type = PatchDatabase;    // Try the database then
    else
      info->patch_type = PatchNone;
  }
  else {
    // Use the specified patch type.
    info->patch_type = st->patch_policy;

    // Downgrade to no patches if the specified was not found.
    if ((info->patch_type == PatchDatabase && !info->patches_datab_found) ||
        (info->patch_type == PatchEngine   && !info->patches_cache_found))
      info->patch_type = PatchNone;
  }

  if (info->patch_type == PatchHack)
    load_hack_record(info);
  fallback_hack_to_database(info);

  // Fill defaults as requested if possible.
  info->rtc_patch_enabled = st->use_rtc && rtcemu_avail(info);
#ifdef HACK_ENHANCED_2
  info->use_dsaving = false;
#endif
  bool allowigm = load_sdram ? ingame_menu_avail_sdram(info) : ingame_menu_avail_flash(info);
  info->ingame_menu_enabled = st->use_igm && allowigm;
  bool allowds = load_sdram ? dirsav_avail_sdram(info) : dirsav_avail_flash(info);

  info->use_dsaving = st->use_dsaving && allowds;
#ifdef HACK_ENHANCED_2
  if (load_sdram && info->use_dsaving)
    info->ingame_menu_enabled &= ingame_menu_avail_sdram(info);
#endif

  return true;
}

static void prepare_gba_cheats(const char *gcode, uint8_t ver, t_load_gba_lcfg *data, const char *fn, bool prefer_cheats) {
  // Attempt to find a cheat file if cheats are enabled.
  data->cheats_size = 0;
  data->cheats_error = 0;
  data->cheats_found = false;
  if (enable_cheats) {
    strcpy(data->cheatsfn, fn);
    replace_extension(data->cheatsfn, ".cht");
    data->cheats_found = check_file_exists(data->cheatsfn);
    if (!data->cheats_found) {
      replace_extension(data->cheatsfn, ".cheats");
      data->cheats_found = check_file_exists(data->cheatsfn);
    }
    if (!data->cheats_found) {
      WRITE_LOG("No cheat file found at '%s'", data->cheatsfn);
      // Create a path using the game ID and version.
      npf_snprintf(data->cheatsfn, sizeof(data->cheatsfn), CHEATS_PATH "%c%c%c%c-%02x.cht",
                   gcode[0], gcode[1], gcode[2], gcode[3], ver);
      data->cheats_found = check_file_exists(data->cheatsfn);
      WRITE_LOG("No cheat file found at '%s'", data->cheatsfn);
    }
      // Load the cheats into memory if enabled.
      if (data->cheats_found) {
        // Load the cheats to the ROM area, just after the font pack. This is for easier relocation.
        uint8_t *cheat_area = (uint8_t*)(ROM_FONTBASE_U8 + font_block_size());
        unsigned max_area = 1536*1024 - font_block_size();    // 1.5MB is reserved at the end.
        int cheatsz = open_read_cheats(cheat_area, max_area, data->cheatsfn);
        if (cheatsz < 0) {
          data->cheats_found = false;
          data->cheats_error = cheat_error_code;
          WRITE_LOG("Cheat import failed at line %u, reason %u", cheat_error_line, cheat_error_code);
        } else
          data->cheats_size = cheatsz;

        WRITE_LOG("Loaded cheats returned %d", cheatsz);
      }
  }
  data->use_cheats = enable_cheats && data->cheats_found && prefer_cheats;
}

static void prepare_gba_settings(t_load_gba_lcfg *data, bool uses_dsaving, uint32_t rtcts, bool game_no_save) {
  // Calculate the .sav file name, and check its existance.
  data->savefile_found = check_file_exists(data->savefn);
  if (data->savefile_found)
    WRITE_LOG("Savefile found at '%s'", data->savefn);
  else
    WRITE_LOG("No savefile found for '%s'", data->savefn);

  // Use default settings (and file existance) to fill in default choice.
  // DirectSaving enabled overrides the other settings.
  if (uses_dsaving) {
    data->sram_load_type = data->savefile_found ? SaveLoadSav : SaveLoadReset;
    data->sram_save_type = SaveDirect;
  }
  else {
    data->sram_load_type = game_no_save         ? SaveLoadDisable :
                           !autoload_default    ? SaveLoadDisable :
                           data->savefile_found ? SaveLoadSav :
                                                  SaveLoadReset;
    data->sram_save_type = autosave_default && !game_no_save ? SaveReboot : SaveDisable;
  }

  data->rtcval = rtcts;
  data->rtcspeed = rtcspeed_default;
}


static void browser_open_gba(const char *fn, uint32_t fs, bool prompt_patchgen) {
  if (fs > MAX_GBA_ROM_SIZE) {
    // The ROM is too big to be loaded!
    spop.alert_msg = msgs[lang_id][MSG_ERR_TOOBIG];
  } else {
    // Default to global settings (in case the file is not found).
    t_rom_load_settings ld_sett = {
      .patch_policy = patcher_default,
      .use_igm = ingamemenu_default,
      .use_rtc = rtcpatch_default,
      .use_dsaving = autosave_prefer_ds
    };
    t_rom_launch_settings lh_sett = {
      .use_cheats = true,              // Defaults to true (just preferred, might be disabled/N/A)
      .rtcts = rtcvalue_default
    };
    // Check for any game-specific config file, so we don't have to guess the config.
    // The config file can be partial, hence the defaults.
    load_rom_settings(fn, &ld_sett, &lh_sett);

    if (!prepare_gba_info(&spop.p.load.i, &ld_sett, fn, fs, true))
      spop.alert_msg = msgs[lang_id][ld_sett.patch_policy == PatchHack ? MSG_HACKPATCH_FAIL : MSG_ERR_READ];
    else {
      const t_rom_header *rmh = &spop.p.load.i.romh;

      // If patch engine is selected but no patches found, prompt for generation.
      // If auto is selected and no patches nor DB entries found, do prompt too.
      // A Hack miss that also misses the default database must be visible before
      // the original ROM is allowed to run without patch-dependent features.
      bool no_patches = (ld_sett.patch_policy == PatchAuto &&
                         !spop.p.load.i.patches_datab_found && !spop.p.load.i.patches_cache_found);
      bool no_hack_patches = (ld_sett.patch_policy == PatchHack &&
                              !spop.p.load.i.patches_hack_found &&
                              !spop.p.load.i.patches_datab_found);
      bool no_engine  = (ld_sett.patch_policy == PatchEngine && !spop.p.load.i.patches_cache_found);
      bool issfw = is_superfw(rmh);

      if (prompt_patchgen && !issfw && (no_patches || no_hack_patches || no_engine)) {
        // No patches found, ask the user if they want to generate patches
        // using the patch engine.
        spop.qpop.message = msgs[lang_id][no_patches ? MSG_Q1_NOPATCH : MSG_Q1_PATCHENG];
        spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
        spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
        spop.qpop.option = 0;
        spop.qpop.callback = patch_gen_callback;
        spop.qpop.clear_popup_ok = true;
        return;
      }

      // What if the game doesn't have a save method? Select sane defaults.
      const t_patch *p = get_game_patch(&spop.p.load.i);
      bool game_no_save = (p && p->save_mode == SaveTypeNone) || issfw;

      // Attempt to find a cheat file if cheats are enabled.
      prepare_gba_cheats((char*)&rmh->gcode[0], rmh->version, &spop.p.load.l, fn, lh_sett.use_cheats);

      // Load and set default and sane settings honoring defaults and preferences.
      sram_filename_calc(fn, spop.p.load.l.savefn, save_path_default);
      prepare_gba_settings(&spop.p.load.l, spop.p.load.i.use_dsaving, lh_sett.rtcts, game_no_save);
      if (spop.p.load.i.rtc_patch_enabled) {
        char path[MAX_FN_LEN];
        rtc_state_path(fn, path);
        rtc_state_load(path, &spop.p.load.l.rtcval, &spop.p.load.l.rtcspeed);
      }

      // Show load ROM menu.
      spop.pop_num = POPUP_GBA_LOAD;
      spop.anim = 0;
      spop.submenu = GbaLoadPopInfo;
      spop.selector = GBALoadButt;
      #ifdef SUPERCHIS_IO
      xmb_game_open();
      #endif
    }
  }
}

#ifdef SUPPORT_NORGAMES
static void browser_open_nor(const t_flash_game_entry * e) {
  // Use attributes to determine patched save method.
  const bool game_no_save = GET_GATTR_SAVEM(e->gattrs) <= SaveTypeNone;
  const bool game_uses_dsaving = (e->gattrs & GATTR_SAVEDS);

  t_rom_launch_settings lh_sett = {
    .use_cheats = true,              // Defaults to true (just preferred, might be disabled/N/A)
    .rtcts = rtcvalue_default
  };
  load_rom_settings(e->game_name, NULL, &lh_sett);

  // Attempt to find a cheat file if cheats are enabled.
  prepare_gba_cheats((char*)&e->gamecode, e->gamever, &spop.p.norld.l, e->game_name, lh_sett.use_cheats);

  // Load and set default and sane settings honoring defaults and preferences.
  sram_filename_calc(e->game_name, spop.p.norld.l.savefn, save_path_nor_default);
  WRITE_LOG("loadp: %d savep: %d uses_ds: %d gamens: %d",
            spop.p.norld.l.sram_load_type, spop.p.norld.l.sram_save_type,
            game_uses_dsaving, game_no_save);
  prepare_gba_settings(&spop.p.norld.l, game_uses_dsaving, lh_sett.rtcts, game_no_save);
  if (e->gattrs & GATTR_RTC) {
    char path[MAX_FN_LEN];
    rtc_state_path(e->game_name, path);
    rtc_state_load(path, &spop.p.norld.l.rtcval, &spop.p.norld.l.rtcspeed);
  }

  // Save entry pointer
  spop.p.norld.e = e;

  // Show load ROM menu.
  spop.pop_num = POPUP_GBA_NORLOAD;
  spop.submenu = GbaLoadPopInfo;
  spop.selector = 0;
  #ifdef SUPERCHIS_IO
  xmb_game_open();
  #endif
}
#endif

void patch_gen_callback(bool confirm) {
  // Generate patches if confirm was selected
  if (confirm) {
    generate_patches_progress(spop.p.load.i.romfn, spop.p.load.i.romfs);
    spop.alert_msg = msgs[lang_id][MSG_PATCHGEN_OK];
  }

  // Either way, show the popup screen afterwards without prompt
  browser_open_gba(spop.p.load.i.romfn, spop.p.load.i.romfs, false);
}

static void load_patchdb_action(bool confirm) {
  if (confirm) {
    FIL fd;
    FRESULT res = f_open(&fd, spop.p.pdb_ld.fn, FA_READ);
    if (res != FR_OK) {
      spop.alert_msg = msgs[lang_id][MSG_ERR_GENERIC];
      return;
    } else {
      for (unsigned off = 0; off < spop.p.pdb_ld.fs; off += 1024) {
        UINT rdbytes;
        uint32_t tmp[1024/4];
        if (FR_OK != f_read(&fd, tmp, sizeof(tmp), &rdbytes)) {
          spop.alert_msg = msgs[lang_id][MSG_ERR_GENERIC];
          return;
        }

        set_supercard_mode(MAPPED_SDRAM, true, false);
        dma_memcpy32(ROM_PATCHDB_U8 + off, tmp, sizeof(tmp)/4);
        set_supercard_mode(MAPPED_SDRAM, true, true);
      }
    }
    spop.alert_msg = msgs[lang_id][MSG_OK_GENERIC];
  }
}

unsigned guess_file_type(const uint8_t *header) {
  const t_rom_header *gbah = (t_rom_header*)header;
  union {
    uint32_t sig;
    uint32_t data[0];
  } *hdr = (void*)header;

  if (gbah->fixed == 0x96 && gbah->unit_code == 0x00 && gbah->devtype == 0x00 &&
      header[3] == 0xEA /* Starts with an unconditional branch */ &&
      validate_gba_header(header))
    return FileTypeGBA;
  else if (validate_gb_header(&header[0x100]))
    return FileTypeGB;
  else if (hdr->sig == 0x1A53454E)
    return FileTypeNES;
  else if (hdr->sig == 0x31424450)
    return FileTypePatchDB;
  else if (hdr->data[3] == 0x4B4E5320 && hdr->data[6] == 0x4E4F4954)
    return FileTypeNGP;

  return FileTypeUnknown;
}

static bool insert_recent_flush(const char *fn, unsigned flags) {
  // Insert element.
  smenu.recent.maxentries = insert_recent_fn(sdr_state->rentries, smenu.recent.maxentries, fn, flags);
  return recent_flush(sdr_state->rentries, smenu.recent.maxentries);
}

static bool delete_recent_flush(unsigned entry_num) {
  smenu.recent.maxentries = delete_recent(sdr_state->rentries, smenu.recent.maxentries, entry_num);

  smenu.recent.selector = MIN(smenu.recent.maxentries - 1, smenu.recent.selector);
  if (!smenu.recent.maxentries)
    smenu.menu_tab = MENUTAB_ROMBROWSE;

  return recent_flush(sdr_state->rentries, smenu.recent.maxentries);
}

static void recent_reload() {
  smenu.recent.selector = 0;
  smenu.recent.seloff = 0;
  smenu.anim_state = 0;
  smenu.recent.maxentries = recent_load(RECENT_FILEPATH, sdr_state->rentries);
}

#ifdef SUPERCHIS_IO
static void orbit_ignite(void);
static void orbit_cancel(void);
static void orbit_progress(unsigned done, unsigned total);
#define GAME_PROGRESS orbit_progress
#else
#define GAME_PROGRESS loadrom_progress
#endif

void start_emu_game(const t_emu_loader *ldinfo, const char *fn, uint32_t fs) {
  // Load: Sav/Reset Save: Reboot/Disable
  sram_filename_calc(fn, spop.p.load.l.savefn, save_path_default);
  t_sram_load_policy lp = check_file_exists(spop.p.load.l.savefn) ? SaveLoadSav : SaveLoadReset;
  unsigned errsave = prepare_sram_based_savegame(lp, SaveReboot, spop.p.load.l.savefn);
  if (errsave) {
    unsigned errmsg = (errsave == ERR_SAVE_BADSAVE)   ? MSG_ERR_SAVERD :
                                                        MSG_ERR_SAVEWR;
    spop.alert_msg = msgs[lang_id][errmsg];
  }
  else {
    // Try to load the emu and ROM, keep trying if there's more than one emulatior option.
    #ifdef SUPERCHIS_IO
    orbit_ignite();
    #endif
    unsigned errcode = ERR_LOAD_NOEMU;
    while (ldinfo->emu_name) {
      if (recent_menu)
        insert_recent_flush(fn, FLAG_RECENT_SD);

      errcode = load_extemu_rom(fn, fs, ldinfo, GAME_PROGRESS);
      if (!errcode) return;
      if (errcode != ERR_LOAD_NOEMU)
        break;
      ldinfo++;
    }
    #ifdef SUPERCHIS_IO
    orbit_cancel();
    #endif
    unsigned errmsg = (errcode == ERR_LOAD_NOEMU) ? MSG_ERR_NOEMU :
                                                    MSG_ERR_READ;
    spop.alert_msg = msgs[lang_id][errmsg];
  }
}

NOINLINE static void browser_open(const char *fn, uint32_t fs) {
  const char *ext = find_extension(fn);
  if (ext && !strcasecmp(ext, "gba"))
    // GBA ROMs (most likely)
    browser_open_gba(fn, fs, true);
  else if (ext && !strcasecmp(ext, "sav")) {
    spop.pop_num = POPUP_SAVFILE;
    spop.selector = SavMAX;
    strbcpy(spop.p.savopt.savfn, fn, sizeof(spop.p.savopt.savfn));
  }
  else if (ext && !strcasecmp(ext, "fw")) {
    // A SuperFW firmware update is selected!
    if (!enable_flashing)
      spop.alert_msg = msgs[lang_id][MSG_FWUP_DISABLED];
    else if (fs > FW_MAX_SIZE_KB*1024 || (flashinfo.size && fs > flashinfo.size))
      spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRSZ];
    else {
      // Read the header and perform some more basic checks!
      FIL fd;
      FRESULT res = f_open(&fd, fn, FA_READ);
      if (res != FR_OK)
        spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRRD];
      else {
        UINT rdbytes;
        uint8_t tmp[512];
        if (FR_OK != f_read(&fd, tmp, sizeof(tmp), &rdbytes) || rdbytes != sizeof(tmp))
          spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRRD];
        else if (!validate_gba_header(tmp))  // Is it a valid GBA ROM header?
          spop.alert_msg = msgs[lang_id][MSG_FWUP_BADHD];
        else {
          spop.p.update.issfw = check_superfw(tmp, &spop.p.update.superfw_ver);
          spop.p.update.fw_size = fs;
          spop.p.update.curr_state = FlashingReady;
          spop.pop_num = POPUP_FWFLASH;
          strbcpy(spop.p.update.fn, fn, sizeof(spop.p.update.fn));
          f_close(&fd);
        }
      }
    }
  }
  else {
    // Any emulator-based console supported
    if (ext) {
      const t_emu_loader *ldinfo = get_emu_info(ext);
      if (ldinfo) {
        start_emu_game(ldinfo, fn, fs);
        return;
      }
    }

    // Attempt to load the file magic and detect what kind of file this is.
    if (fs >= 512) {
      FIL fi;
      if (FR_OK == f_open(&fi, fn, FA_READ)) {
        uint32_t tmphdr[512 / 4];
        UINT rdbytes;
        if (FR_OK == f_read(&fi, tmphdr, sizeof(tmphdr), &rdbytes) && rdbytes == sizeof(tmphdr)) {
          unsigned guesstype = guess_file_type((uint8_t*)tmphdr);
          switch (guesstype) {
          case FileTypeGBA:
            browser_open_gba(fn, fs, true); break;
          case FileTypeGB:
            start_emu_game(get_emu_info("gbc"), fn, fs);
            break;
          case FileTypeNES:
            start_emu_game(get_emu_info("nes"), fn, fs);
            break;
          case FileTypeNGP:
            start_emu_game(get_emu_info("ngp"), fn, fs);
            break;
          case FileTypePatchDB:
            strbcpy(spop.p.pdb_ld.fn, fn, sizeof(spop.p.pdb_ld.fn));
            spop.p.pdb_ld.fs = fs;
            spop.qpop.message = msgs[lang_id][MSG_Q3_LOADPDB];
            spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
            spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
            spop.qpop.option = 0;
            spop.qpop.callback = load_patchdb_action;
            spop.qpop.clear_popup_ok = false;
            break;
          default:
            spop.alert_msg = msgs[lang_id][MSG_ERR_UNKTYP];
            break;
          };
        }
        f_close(&fi);
      }
    }
  }
}

static void browser_reload_sort() {
  // We take the list of files and sort them using a list of pointers instead of
  // actually copying entries. Faster, less memory and allows us to play with it later.

  // Init pointer table, then sort them.
  for (unsigned i = 0; i < smenu.browser.filecount; i++)
    sdr_state->fileorder[i] = &sdr_state->fentries[i];

  heapsort4(sdr_state->fileorder, smenu.browser.filecount, sizeof(t_centry*) / sizeof(uint32_t), filesort);
}

static void browser_reload_filter() {
  // Process the sorted pointer table and filter out files that we don't want to display.

  unsigned fcount = 0;
  for (unsigned i = 0; i < smenu.browser.filecount; i++) {
    if (hide_hidden && ishidden(sdr_state->fileorder[i]))
      continue;

    sdr_state->filefilter[fcount++] = sdr_state->fileorder[i];
  }

  if (smenu.browser.selector >= fcount)
    smenu.browser.selector = fcount ? fcount - 1 : 0;
  smenu.browser.seloff = MAX(0, smenu.browser.selector - BROWSER_ROWS / 2);
  smenu.browser.dispentries = fcount;
}

// Loads a new directory list in the ROM browser.
// TODO: Implement filtering (.gba/.rom/.bin... etc) using settings
static void browser_reload() {
  smenu.anim_state = 0;

  unsigned fcount = 0;
  DIR d;
  if (FR_OK != f_opendir(&d, smenu.browser.cpath))
    return;   // FIXME: Implement error reporting!

  while (1) {
    FILINFO info;
    if (f_readdir(&d, &info) != FR_OK || !info.fname[0])
      break;

    if (fcount >= BROWSER_MAXFN_CNT)
      break;

    t_centry *e = &sdr_state->fentries[fcount++];
    e->filesize = (uint32_t) info.fsize;  // TODO: Support 4GB+ files?
    e->isdir = (info.fattrib & AM_DIR) ? 1 : 0;
    e->attr = info.fattrib;
    unsigned length = sortable_utf8_u16(info.fname, e->sortname);
    // 排序键转换已经走到文件名末尾。带结束符按半字向上取整后传输。
    dma_memcpy16(e->fname, info.fname, length/2+1);
  }
  f_closedir(&d);

  smenu.browser.filecount = fcount;

  // Sort and filter the new list of files/dirs
  browser_reload_sort();
  browser_reload_filter();
}

// Loads NOR game entries so they can be browsed.
static void flashbrowser_reload() {
  #ifdef SUPPORT_NORGAMES
  smenu.fbrowser.selector = 0;
  smenu.anim_state = 0;

  if (!flashmgr_load(ROM_FLASHMETA_ADDR, FLASH_METADATA_SIZE, (t_reg_entry*)&sdr_state->nordata))
    // No data found, reset the entries
    memset(&sdr_state->nordata, 0, sizeof(sdr_state->nordata));

  // Calculate block usage, free space, etc.
  smenu.fbrowser.usedblks = 0;
  for (unsigned i = 0; i < sdr_state->nordata.gamecnt; i++) {
    const t_flash_game_entry *e = &sdr_state->nordata.games[i];
    for (unsigned j = 0; j < MAX_GAME_BLOCKS; j++)
      if (e->blkmap[j])
        smenu.fbrowser.usedblks++;
  }
  smenu.fbrowser.freeblks = NOR_GAMEBLOCK_COUNT - smenu.fbrowser.usedblks;

  smenu.fbrowser.maxentries = sdr_state->nordata.gamecnt;
  heapsort4(sdr_state->nordata.games, smenu.fbrowser.maxentries, sizeof(t_flash_game_entry) / sizeof(uint32_t), romsort);
  #endif
}

static inline void render_icon(unsigned x, unsigned y, unsigned iconn) {
  fobjs[objnum++] = (t_oamobj){x, y, 8*iconn};
}

static inline void render_icon_trans(unsigned x, unsigned y, unsigned iconn) {
  fobjs[objnum++] = (t_oamobj){x, y | 0x0400, 8*iconn};
}

// Guess the file type based on the file name.
static unsigned guessicon(const char *path) {
  const char *ext = find_extension(path);

  if (ext) {
    static const struct {
      const char *ext;
      unsigned icon;
    } exticon[] = {
      {"gba", ICON_GBACART},
      {"gb",  ICON_GBCART},
      {"gbc", ICON_GBCCART},
      {"nes", ICON_NESCART},
      {"sms", ICON_SMSCART},
      {"fw",  ICON_UPDFILE},
    };
    for (unsigned i = 0; i < sizeof(exticon)/sizeof(exticon[0]); i++)
      if (!strcasecmp(exticon[i].ext, ext))
        return exticon[i].icon;
  }

  return ICON_BINFILE;
}

// Draws text adding some support for overflow.
#define THREEDOTS_WIDTH  9
static const char *truncate_text(const char *t, unsigned maxw, char *tmpbuf) {
  unsigned numchars = font_width_cap(t, maxw - THREEDOTS_WIDTH);
  memcpy(tmpbuf, t, numchars);
  memcpy(&tmpbuf[numchars], "...", 4);
  return tmpbuf;
}

static const char *fit_text_ovf(const char *t, unsigned maxw, char *tmpbuf) {
  return font_width(t) <= maxw ? t : truncate_text(t,maxw,tmpbuf);
}

static void draw_text_ovf(const char *t, volatile uint8_t *frame, unsigned x, unsigned y, unsigned maxw) {
  char tmpbuf[256];
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x];
  draw_text_idx8_bus16(fit_text_ovf(t,maxw,tmpbuf), basept, SCREEN_WIDTH, FT_COLOR);
}

#ifndef SUPERCHIS_IO
static void draw_text_leftovf(const char *t, volatile uint8_t *frame, unsigned x, unsigned y, unsigned maxw) {
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x];
  unsigned numchars = font_width_lcap(t, maxw - THREEDOTS_WIDTH);
  if (numchars) {
    draw_text_idx8_bus16("...", basept, SCREEN_WIDTH, FT_COLOR);
    draw_text_idx8_bus16(&t[numchars], basept + THREEDOTS_WIDTH, SCREEN_WIDTH, FT_COLOR);
  } else {
    draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, FT_COLOR);
  }
}

#endif

static void draw_scrolling_text(const char *t, volatile uint8_t *frame, int x, unsigned y,
                                unsigned maxw, unsigned *franim, unsigned ink) {
  #ifdef SUPERCHIS_IO
  x += xmb_page_x;
  #endif
  unsigned skip = MAX(0,-x);
  if (skip >= maxw || x >= SCREEN_WIDTH) return;
  int left = MAX(0,x);
  unsigned visible = MIN(maxw-skip, (unsigned)(SCREEN_WIDTH-left));
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + left];
  // 跑马灯起步前只画可见部分，长文件名也能在展开的末帧交付画面。
  if (*franim <= ANIM_INITIAL_WAIT || font_width(t) <= maxw)
    draw_text_idx8_bus16_range(t,basept,skip,visible,SCREEN_WIDTH,ink);
  else {
    unsigned anim = (*franim - ANIM_INITIAL_WAIT) >> 4;

    // Wrap around once the text end reaches the mid point aprox.
    char tmpbuf[540];
    strcpy(tmpbuf, t);
    strcat(tmpbuf, "      ");
    unsigned pixw = font_width(tmpbuf);
    if (anim > pixw)
      *franim = ANIM_INITIAL_WAIT + ((anim - pixw) << 4);
    strcat(tmpbuf, t);

    draw_text_idx8_bus16_range(tmpbuf, basept, anim+skip, visible, SCREEN_WIDTH, ink);
  }
}

static inline void draw_text_ovf_rotate(const char *t, volatile uint8_t *frame, unsigned x, unsigned y,
                                        unsigned maxw, unsigned *franim) {
  draw_scrolling_text(t,frame,x,y,maxw,franim,FT_COLOR);
}

static void draw_box_outline(volatile uint8_t *frame, unsigned left, unsigned right, unsigned top, unsigned bottom, uint8_t color) {
  dma_memset16(&frame[SCREEN_WIDTH * top + left], dup8(color), (right - left) / 2);
  dma_memset16(&frame[SCREEN_WIDTH * (top + 1) + left], dup8(color), (right - left) / 2);
  dma_memset16(&frame[SCREEN_WIDTH * (bottom - 1) + left], dup8(color), (right - left) / 2);
  dma_memset16(&frame[SCREEN_WIDTH * (bottom - 2) + left], dup8(color), (right - left) / 2);
  while (top < bottom) {
    *((uint16_t*)&frame[SCREEN_WIDTH * top + left]) = dup8(color);
    *((uint16_t*)&frame[SCREEN_WIDTH * top + right - 2]) = dup8(color);
    top++;
  }
}

static void draw_box_full(
  volatile uint8_t *frame, unsigned left, unsigned right, unsigned top, unsigned bottom,
  uint8_t outlinecolor, uint8_t bgcolor
) {
  draw_box_outline(frame, left, right, top, bottom, outlinecolor);
  for (unsigned i = top + 2; i < bottom - 2; i++)
    dma_memset16(&frame[SCREEN_WIDTH * i + left + 2], dup8(bgcolor), (right - left - 4) / 2);
}

#ifdef SUPERCHIS_IO
static void xmb_selection(int left, int right, int y);
#endif

static void draw_button_box(
  volatile uint8_t *frame, unsigned left, unsigned right, unsigned top, unsigned bottom, bool selected
) {
  #ifdef SUPERCHIS_IO
  if (selected)
    xmb_selection(left,right,top+2);
  #else
  if (selected)
    draw_box_full(frame, left, right, top, bottom, FG_COLOR, HI_COLOR);
  else
    draw_box_outline(frame, left, right, top, bottom, FG_COLOR);
  #endif
}


#ifndef SUPERCHIS_IO
static void draw_rightj_text(const char *t, volatile uint8_t *frame, unsigned x, unsigned y) {
  unsigned twidth = font_width(t);
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x - twidth];
  draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, FT_COLOR);
}

#endif

static void draw_central_text(const char *t, volatile uint8_t *frame, unsigned x, unsigned y) {
  unsigned twidth = font_width(t);
  #ifdef SUPERCHIS_IO
  if (xmb_page_x) {
    int start = (int)x-(int)twidth/2+xmb_page_x;
    int left = MAX(0,start);
    if (left < SCREEN_WIDTH)
      draw_text_idx8_bus16_range(t,(uint8_t*)frame+y*SCREEN_WIDTH+left,left-start,SCREEN_WIDTH-left,SCREEN_WIDTH,FT_COLOR);
    return;
  }
  #endif
  uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x - twidth / 2];
  draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, FT_COLOR);
}

static void draw_central_text_ovf(const char *t, volatile uint8_t *frame, unsigned x, unsigned y, unsigned maxw) {
  unsigned twidth = font_width(t);
  if (twidth <= maxw) {
    uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x - twidth / 2];
    draw_text_idx8_bus16(t, basept, SCREEN_WIDTH, FT_COLOR);
  } else {
    char tmpbuf[256];
    unsigned numchars = font_width_cap(t, maxw - THREEDOTS_WIDTH);
    memcpy(tmpbuf, t, numchars);
    memcpy(&tmpbuf[numchars], "...", 4);
    uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x - maxw / 2];
    draw_text_idx8_bus16(tmpbuf, basept, SCREEN_WIDTH, FT_COLOR);
  }
}

static void draw_central_text_wrapped(const char *t, volatile uint8_t *frame, unsigned x, unsigned y, unsigned maxw) {
  while (*t) {
    char tmp[128];
    unsigned outw;
    unsigned linechars = font_width_cap_space(t, maxw, &outw);
    unsigned charcnt = linechars ?: utf8_strlen(t);
    uint8_t *basept = (uint8_t*)&frame[y * SCREEN_WIDTH + x - outw / 2];

    memcpy(tmp, t, charcnt);
    tmp[charcnt] = 0;
    draw_text_idx8_bus16(tmp, basept, SCREEN_WIDTH, FT_COLOR);

    t += charcnt;      // Advance text
    y += 16;           // Move down in the buffer
  }
}

#ifdef SUPERCHIS_IO
#include "xmb_menu.inc"
#else
void render_recent(volatile uint8_t *frame) {
  // Render the list from memory.
  for (unsigned i = 0; i < RECENT_ROWS; i++) {
    if (smenu.recent.seloff + i >= smenu.recent.maxentries)
      break;

    t_rentry *e = &sdr_state->rentries[smenu.recent.seloff + i];
    char *fn = &e->fpath[e->fname_offset];
    render_icon(2, (i+1)*16, guessicon(fn));

    // Animate the row entries if they are too long!
    if (i == smenu.recent.selector - smenu.recent.seloff)
      draw_text_ovf_rotate(fn, frame, 20, (1 + i) * 16,
                           SCREEN_WIDTH - 24, &smenu.anim_state);
    else
      draw_text_ovf(fn, frame, 20, (1 + i) * 16, SCREEN_WIDTH - 24);
  }

  for (unsigned i = 0; i < 240; i += 16)
    render_icon_trans(i, (smenu.recent.selector - smenu.recent.seloff + 1)*16, 63);
}

#ifdef SUPPORT_NORGAMES
void render_flashbrowser(volatile uint8_t *frame) {
  // Render bar below to show block info
  dma_memset16(&frame[240*144], dup8(FG_COLOR), 240*16/2);

  // Render the list from memory.
  if (!smenu.fbrowser.maxentries)
    draw_central_text(msgs[lang_id][MSG_NOR_EMPTY], frame, SCREEN_WIDTH/2, SCREEN_HEIGHT/2-8);
  else {
    for (unsigned i = 0; i < NORGAMES_ROWS; i++) {
      if (smenu.fbrowser.seloff + i >= smenu.fbrowser.maxentries)
        break;

      const t_flash_game_entry *e = &sdr_state->nordata.games[smenu.fbrowser.seloff + i];
      render_icon(2, (i+1)*16, ICON_GBACART);

      // Animate the row entries if they are too long!
      char szstr[16];
      human_size(szstr, sizeof(szstr), e->numblks * NOR_BLOCK_SIZE);
      draw_rightj_text(szstr, frame, SCREEN_WIDTH - 2, (1 + i) * 16);

      // Animate the row entries if they are too long!
      const char *romname = &e->game_name[e->bnoffset];
      if (i == smenu.fbrowser.selector - smenu.fbrowser.seloff)
        draw_text_ovf_rotate(romname, frame, 20, (1 + i) * 16,
                             SCREEN_WIDTH - 26 - font_width(szstr), &smenu.anim_state);
      else
        draw_text_ovf(romname, frame, 20, (1 + i) * 16, SCREEN_WIDTH - 26 - font_width(szstr));
    }

    for (unsigned i = 0; i < 240; i += 16)
      render_icon_trans(i, (smenu.fbrowser.selector - smenu.fbrowser.seloff + 1)*16, 63);
  }

  char tmp[32], tmp1[32], tmp2[32];
  npf_snprintf(tmp, sizeof(tmp), "%u/%d", smenu.fbrowser.selector + 1, smenu.fbrowser.maxentries);
  draw_rightj_text(tmp, frame, SCREEN_WIDTH - 1, 1);

  human_size(tmp1, sizeof(tmp1), smenu.fbrowser.usedblks * NOR_BLOCK_SIZE);
  human_size(tmp2, sizeof(tmp2), NOR_GAMEBLOCK_COUNT * NOR_BLOCK_SIZE);
  npf_snprintf(tmp, sizeof(tmp), "Flash usage: %s/%s", tmp1, tmp2);
  draw_text_ovf(tmp, frame, 8, 144, SCREEN_WIDTH - 16);
}
#endif

void render_browser(volatile uint8_t *frame) {
  // Render bar below to show path URI
  dma_memset16(&frame[240*144], dup8(FG_COLOR), 240*16/2);

  if (!smenu.browser.dispentries)
    draw_central_text(msgs[lang_id][MSG_BROW_EMPTY], frame, SCREEN_WIDTH/2, SCREEN_HEIGHT/2-8);
  else {
    for (unsigned i = 0; i < BROWSER_ROWS; i++) {
      if (smenu.browser.seloff + i >= smenu.browser.dispentries)
        break;

      char szstr[16] = {0};
      t_centry *e = sdr_state->filefilter[smenu.browser.seloff + i];

      unsigned iconidx = ishidden(e)        ? ((e->attr & AM_DIR) ? ICON_HFOLDER : ICON_HFILE) :
                         (e->attr & AM_DIR) ? ICON_FOLDER :
                         guessicon(e->fname);

      render_icon(2, (i+1)*16, iconidx);

      if (!(e->attr & AM_DIR)) {
        human_size(szstr, sizeof(szstr), e->filesize);
        draw_rightj_text(szstr, frame, SCREEN_WIDTH - 2, (1 + i) * 16);
      }

      // Animate the row entries if they are too long!
      if (i == smenu.browser.selector - smenu.browser.seloff)
        draw_text_ovf_rotate(e->fname, frame, 20, (1 + i) * 16,
                             SCREEN_WIDTH - 26 - font_width(szstr), &smenu.anim_state);
      else
        draw_text_ovf(e->fname, frame, 20, (1 + i) * 16, SCREEN_WIDTH - 26 - font_width(szstr));
    }

    for (unsigned i = 0; i < 240; i += 16)
      render_icon_trans(i, (smenu.browser.selector - smenu.browser.seloff + 1)*16, 63);
  }

  // Draw path, cut left part if necessary.
  draw_text_leftovf(smenu.browser.cpath, frame, 8, 144, SCREEN_WIDTH - 8);

  char selinfo[16];
  npf_snprintf(selinfo, sizeof(selinfo), "%u/%d", smenu.browser.selector + 1, smenu.browser.dispentries);
  draw_rightj_text(selinfo, frame, SCREEN_WIDTH - 1, 1);
}

#endif

void render_fw_flash_popup(volatile uint8_t *frame) {
  #ifndef SUPERCHIS_IO
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);
  draw_central_text(msgs[lang_id][MSG_FWUPD_MENU], frame, 120, 30);
  #endif

  draw_box_outline(frame, 16, 224, 64, 92, FG_COLOR);
  if (spop.p.update.issfw) {
    char tmp[32];
    npf_snprintf(tmp, sizeof(tmp), "SuperFW (ver %lu.%lu)",
                 spop.p.update.superfw_ver >> 16,
                 spop.p.update.superfw_ver & 0xFFFF);
    draw_central_text(tmp, frame, 120, 70);
  } else {
    draw_central_text(msgs[lang_id][MSG_FWUPD_UNK], frame, 120, 70);
  }

  const char *smsg[] = {
    msgs[lang_id][MSG_FWUPD_GO],
    msgs[lang_id][MSG_FWUPD_LOADING],
    msgs[lang_id][MSG_FWUPD_CHECKING],
    msgs[lang_id][MSG_FWUPD_ERASING],
    msgs[lang_id][MSG_FWUPD_PROGRAM],
  };

  draw_central_text(smsg[spop.p.update.curr_state], frame, 120, 120);
}

void render_sav_menu_popup(volatile uint8_t *frame) {
  #ifdef SUPERCHIS_IO
  for (unsigned i=0; i<=SavQuit; ++i) {
    unsigned y = 52 + i*XmbRowStep;
    unsigned label = i == SavQuit ? MSG_CANCEL : MSG_SAVOPT_OPT0+i;
    if (i == spop.selector) xmb_center_selection(msgs[lang_id][label],y);
    draw_central_text_ovf(msgs[lang_id][label],frame,120,y,188);
  }
  #else
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);
  for (unsigned i = 0; i < 3; i++) {
    draw_button_box(frame, 20, 220, 32 + 28 * i, 32 + 28 * i + 20, spop.selector == i);
    draw_central_text(msgs[lang_id][MSG_SAVOPT_OPT0 + i], frame, 120, 34 + 28 * i);
  }
  draw_button_box(frame, 20, 220, 124, 144, spop.selector == SavQuit);
  draw_central_text(msgs[lang_id][MSG_CANCEL], frame, 120, 126);
  #endif
}

static void render_gbarom_info(volatile uint8_t *frame, const char *dispname,
                               bool issf, const char *gcode, uint8_t ver, int save_type) {
  char tmp[64];
  const char *romname = file_basename(dispname);
  #ifdef SUPERCHIS_IO
  #define ROM_DETAIL(text,y) xmb_detail_row(frame,text,y)
  ROM_DETAIL(romname, XmbRowTop);
  npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][MSG_XMB_GAME_CODE], gcode);
  ROM_DETAIL(tmp, 76);
  npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][MSG_XMB_GAME_VERSION], ver);
  ROM_DETAIL(tmp, 96);
  const unsigned save_y = 116, save_message = MSG_XMB_GAME_SAVE;
  #else
  draw_central_text(msgs[lang_id][MSG_GBALOAD_MINFO], frame, SCREEN_WIDTH/2, 23);
  unsigned twidth = font_width(romname);
  if (twidth > SCREEN_WIDTH - 20)
    draw_text_ovf_rotate(romname, frame, 10, 52,
                         SCREEN_WIDTH - 20, &spop.anim);
  else
    draw_central_text_ovf(romname, frame, SCREEN_WIDTH/2, 52, SCREEN_WIDTH - 20);
  #define ROM_DETAIL(text,y) draw_central_text_ovf(text, frame, SCREEN_WIDTH/2, y, SCREEN_WIDTH - 20)
  npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][MSG_LOADINFO_GAME], gcode, ver);
  ROM_DETAIL(tmp, 82);
  const unsigned save_y = 102, save_message = MSG_LOADINFO_SAVE;
  #endif

  if (save_type < 0)
    ROM_DETAIL(msgs[lang_id][MSG_LOADINFO_UNKW], save_y);
  else if (issf)
    ROM_DETAIL("SuperFW firmware", save_y);
  else {
    const char *stype[] = {
      msgs[lang_id][MSG_SAVETYPE_NONE],       // SaveTypeNone
      msgs[lang_id][MSG_SAVETYPE_SRAM],       // SaveTypeSRAM
      msgs[lang_id][MSG_SAVETYPE_EEPROM],     // SaveTypeEEPROM4K
      msgs[lang_id][MSG_SAVETYPE_EEPROM],     // SaveTypeEEPROM64K
      msgs[lang_id][MSG_SAVETYPE_FLASH],      // SaveTypeFlash512K
      msgs[lang_id][MSG_SAVETYPE_FLASH],      // SaveTypeFlash1024K
    };
    const char *ssize[] = {
      "0KB",       // SaveTypeNone
      "32KB",      // SaveTypeSRAM
      "0.5KB",     // SaveTypeEEPROM4K
      "8KB",       // SaveTypeEEPROM64K
      "64KB",      // SaveTypeFlash512K
      "128KB",     // SaveTypeFlash1024K
    };

    npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][save_message], stype[save_type], ssize[save_type]);
    ROM_DETAIL(tmp, save_y);
  }

  #undef ROM_DETAIL
  #ifndef SUPERCHIS_IO
  draw_box_full(frame, 20, 220, 132, 152, FG_COLOR, HI_COLOR);
  #endif
}

static const char *patch_option_name(unsigned policy) {
#ifdef HACK_ENHANCED_2
  if (policy == PatchHack) return msgs[lang_id][MSG_HACK_ENHANCED_2];
#endif
  return msgs[lang_id][MSG_PATCH_TYPE0 + policy];
}

static unsigned game_patch_label(const t_load_gba_info *info, unsigned row) {
  #ifdef SUPERCHIS_IO
  if (row == GBAInGameMen) return MSG_XMB_GAME_IGM;
  #endif
  static const unsigned labels[] = { MSG_DEFS_PATCH, MSG_LOADER_SAVET, MSG_LOADER_MENU, MSG_LOADER_RTCE };
  return row == GBAPatchGen ? (info->patch_type == PatchHack ? MSG_HACKDB_RELOAD : MSG_LOADER_PTCH) : labels[row];
}

static unsigned game_loading_label(unsigned row) {
  static const unsigned labels[] = { MSG_LOADER_LOADP, MSG_LOADER_SAVEP, MSG_DEF_RTCVAL, MSG_SETT_LDCHT, MSG_SETT_REMEMB };
  return labels[row];
}

#ifdef SUPERCHIS_IO
// 主线部分选项自带尖括号，仅给当前可调的一行绘制方向提示。
static const char *xmb_value_text(const char *value, char *clean) {
  const char *end = value[0] == '<' ? strrchr(value,'>') : NULL;
  if (!end) return value;
  ++value;
  while (value < end && *value == ' ') ++value;
  while (end > value && end[-1] == ' ') --end;
  unsigned length = MIN(127u,(unsigned)(end-value));
  memcpy(clean,value,length);
  clean[length] = 0;
  return clean;
}

static struct {
  char current[XmbChoiceBytes], previous[XmbChoiceBytes];
  unsigned anim;
  int direction;
} xmb_value_motion;

static void xmb_value_slice(volatile uint8_t *frame, const char *text, int x, int y,
                            int left, int right, unsigned ink) {
  int visible = MAX(left,x);
  if (visible < right)
    draw_text_idx8_bus16_range(text,(uint8_t*)frame+y*SCREEN_WIDTH+visible,visible-x,right-visible,SCREEN_WIDTH,ink);
}

static void xmb_option_row(volatile uint8_t *frame, const char *label, const char *value,
                           int y, bool selected, bool adjustable, unsigned symbol) {
  int x = xmb_column_x;
  int right = OrbitInner;
  xmb_setting_icon(x,y,symbol);
  if (xmb_reuse_options && !selected) return;
  unsigned slot = xmb_option_slot++;
  bool behind = (xmb_picker_open() || xmb_picker.phase) && y+16 > xmb_picker.top &&
                y < xmb_picker.top+4+xmb_picker.count*XmbRowStep;
  int left = x-(symbol ? 30 : 8);
  if (selected) xmb_active_y = y;
  if (behind) {
    int room = OrbitInner-xmb_picker.width-x-6;
    if (selected) {
      int pixels = font_width(label);
      xmb_selection(left,x+MIN(room,pixels)+6,y);
      draw_text_ovf_rotate(label,frame,x,y,room,xmb_game_popup() ? &spop.anim : &smenu.anim_state);
    } else {
      char shortened[128];
      xmb_draw_row(frame,fit_text_ovf(label,room,shortened),x,y,x+room,false,true);
    }
    return;
  }
  bool system = symbol != 0;
  bool active = system && selected && !xmb_page_x;
  if (active) orbit_row_band(frame,y,18,right);
  if (!value) {
    if (selected && !system) {
      int end = x+font_width(label)+8;
      xmb_selection(left,MIN(right+6,end),y);
    }
    if (active)
      draw_text_ovf_rotate(label,frame,x,y,right-x,&smenu.anim_state);
    else
      xmb_draw_row(frame,label,x,y,right,selected,false);
    return;
  }

  // 按实际字宽分配两列，滑动时随整行移动，避免标签与值互相覆盖。
  char clean[128], short_label[256], short_value[128];
  value = xmb_value_text(value,clean);
  int width = OrbitInner-x;
  // 选项名来自固定语言表，左右两列分别缓存。数值宽度只在本次横滑期间复用。
  static const char *labels[2*XmbPanelRows];
  static unsigned widths[2*XmbPanelRows];
  if (xmb_page_x < 0) slot += XmbPanelRows;
  if (labels[slot] != label) {
    labels[slot] = label;
    widths[slot] = font_width(label);
  }
  int name_width = widths[slot];
  int value_width = xmb_page_x ? xmb_page_motion.value_width[slot] : 0;
  if (!value_width) {
    value_width = font_width(value);
    if (xmb_page_x) xmb_page_motion.value_width[slot] = value_width;
  }
  int margin = name_width+value_width+28 <= width ? 10 : 0;
  int gap = 8;
  int limit = width-gap-MIN(name_width,76);
  if (system) {
    // 紧凑布局保留箭头，优先收窄图标、名称和数值之间的留白。
    margin = active && adjustable ? 12 : 0;
    if (active && name_width+value_width+2*margin+gap > width) {
      x -= 6;
      width += 6;
      gap = 4;
      if (adjustable) margin = 8;
    }
    limit = width-gap-2*margin-MIN(name_width,52);
  }
  bool scroll_value = active && value_width>limit;
  if (scroll_value) {
    value_width = limit;
  } else if (value_width>limit) {
    value = truncate_text(value,limit,short_value);
    value_width = font_width(value);
  }
  int value_x = x+width-margin-value_width;
  int label_width = value_x-x-gap-margin;
  unsigned ink = FT_COLOR;
  if (active && adjustable) {
    int field = value_x-margin;
    orbit_field(frame,field,right,y);
    orbit_arrow(frame,field+margin/2-2,y,false);
    orbit_arrow(frame,right-margin/2-2,y,true);
    ink = OrbitInk;
  } else if (system && !selected && !menu_theme) {
    ink = OrbitMuted;
  }
  if (selected && !system) {
    int end = x+MIN(name_width,label_width)+6;
    xmb_selection(left,MIN(right+6,end),y);
  }
  if (x+label_width+xmb_page_x > 0 && x+xmb_page_x < SCREEN_WIDTH) {
    if (selected && name_width > label_width && (!system || smenu.anim_state>ANIM_INITIAL_WAIT)) {
      unsigned *anim = xmb_game_popup() ? &spop.anim : &smenu.anim_state;
      draw_text_ovf_rotate(label,frame,x,y,label_width,anim);
    } else {
      if (name_width > label_width)
        label = truncate_text(label,label_width,short_label);
      xmb_draw_row(frame,label,x,y,MIN(right,x+label_width),selected,false);
    }
  }
  if (selected)
    strbcpy(xmb_value_motion.current,value,sizeof(xmb_value_motion.current));
  if (selected && xmb_value_motion.direction && xmb_scroll.tick < 8) {
    // 只在数值所在区域内滚动，保留名称和两端的方向提示。
    const char *old = xmb_value_motion.previous;
    int old_width = font_width(old);
    int end = value_x+value_width;
    int start = system ? value_x : MAX(x+MIN(name_width,label_width)+8+margin,end-MAX(value_width,old_width));
    int distance = end-start+6;
    int ticks = 8-xmb_scroll.tick;
    int offset = (distance*ticks*ticks+63)/64;
    int dir = xmb_value_motion.direction;
    xmb_value_slice(frame,old,end-old_width-dir*(distance-offset),y,start,end,ink);
    xmb_value_slice(frame,value,value_x+dir*offset,y,start,end,ink);
    value_x = start;
  } else if (scroll_value) {
    draw_scrolling_text(value,frame,value_x,y,value_width,&xmb_value_motion.anim,ink);
  } else if (system && !xmb_page_x) {
    xmb_value_slice(frame,value,value_x,y,value_x,right-margin,ink);
  } else if (value_x+xmb_page_x < right && value_x+value_width+xmb_page_x > 0) {
    xmb_draw_row(frame,value,value_x,y,right,selected,false);
  }
  if (!system && selected && adjustable && margin) {
    xmb_draw_row(frame,"<",value_x-10,y,right,true,false);
    xmb_draw_row(frame,">",x+width-8,y,right,true,false);
  }
}

static bool xmb_game_adjustable(void);
#endif

static void render_game_option(volatile uint8_t *frame, unsigned row, unsigned selector,
                               unsigned label, const char *value) {
  #ifdef SUPERCHIS_IO
  int count = xmb_game_page == XmbGameLoading ? GBALdSetCNT : GBAPatchCNT;
  t_xmb_list list = xmb_list_layout(selector,0,count-1,false);
  if ((int)row < list.first || (int)row > list.last) return;
  int y = xmb_row_y(list,row);
  xmb_option_row(frame,msgs[lang_id][label],value,y,row==selector,
                 row==selector && xmb_game_adjustable(),0);
  #else
  unsigned y = 44 + 18 * row;
  draw_text_ovf(msgs[lang_id][label], frame, 12, y, 224);
  if (value)
    draw_central_text(value, frame, label == MSG_DEFS_PATCH ? 162 : 170, y);
  #endif
}

static const char *render_gbarom_patching(volatile uint8_t *frame, const t_load_gba_info *info, int selector, bool menu_nor_only) {
  unsigned menu_state = info->ingame_menu_enabled ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED;
  unsigned menu_help = MSG_INGAME_I;
  #ifdef SUPPORT_NORGAMES
  if (menu_nor_only) {
    menu_state = MSG_IGM_NOR_ONLY;
    menu_help = MSG_IGM_NOR_HELP;
  }
  #endif
  #ifndef SUPERCHIS_IO
  draw_central_text(msgs[lang_id][MSG_GBALOAD_MPATCH], frame, SCREEN_WIDTH/2, 23);
  #endif
  render_game_option(frame, GBALoadPatch, selector, MSG_DEFS_PATCH, patch_option_name(info->patch_type));
  render_game_option(frame, GBASavePatch, selector, MSG_LOADER_SAVET, msgs[lang_id][MSG_LOADER_ST0 + (info->use_dsaving ? 0 : 1)]);
  render_game_option(frame, GBAInGameMen, selector, game_patch_label(info, GBAInGameMen), msgs[lang_id][menu_state]);
  render_game_option(frame, GBARTCPatch, selector, MSG_LOADER_RTCE, msgs[lang_id][info->rtc_patch_enabled ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED]);
  render_game_option(frame, GBAPatchGen, selector, game_patch_label(info, GBAPatchGen), NULL);
  #ifndef SUPERCHIS_IO
  draw_box_outline(frame, 170 - 20, 170 + 20, 115, 133, FG_COLOR);
  draw_central_text("▸", frame, 170, 116);
  #endif

  return (selector == GBALoadPatch) ? msgs[lang_id][MSG_PATCH_TYPE_I0 + info->patch_type] :
         (selector == GBASavePatch) ? msgs[lang_id][MSG_LOADER_ST_I0 + (info->use_dsaving ? 0 : 1)] :
         (selector == GBAInGameMen) ? msgs[lang_id][menu_help] :
         (selector == GBARTCPatch)  ? msgs[lang_id][MSG_PATCHRTC_I] :
         (selector == GBAPatchGen)  ? msgs[lang_id][info->patch_type == PatchHack ? MSG_PATCH_TYPE_I4 : MSG_PATCHE_I] : NULL;
}

static const char *render_gbarom_loading(volatile uint8_t *frame, const t_load_gba_lcfg *data, bool rtc_patching, int selector) {
  char tmp[64] = "-";
  #ifndef SUPERCHIS_IO
  draw_central_text(msgs[lang_id][MSG_GBALOAD_OPTS], frame, SCREEN_WIDTH/2, 23);
  #endif
  if (rtc_patching) {
    t_dec_date d;
    timestamp2date(data->rtcval, &d);
    npf_snprintf(tmp, sizeof(tmp), "20%02d/%02d/%02d %02d:%02d",
      d.year, d.month, d.day, d.hour, d.min);
  }
  render_game_option(frame, GBALdSetLoadP, selector, MSG_LOADER_LOADP, msgs[lang_id][MSG_LOADER_LOADP0 + data->sram_load_type]);
  render_game_option(frame, GBALdSetSaveP, selector, MSG_LOADER_SAVEP, msgs[lang_id][MSG_LOADER_SAVEP0 + data->sram_save_type]);
  render_game_option(frame, GBALdSetRTC, selector, MSG_DEF_RTCVAL, tmp);
  render_game_option(frame, GBALdSetCheats, selector, MSG_SETT_LDCHT, msgs[lang_id][data->use_cheats ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED]);
  render_game_option(frame, GBALdRemember, selector, MSG_SETT_REMEMB, NULL);
  #ifndef SUPERCHIS_IO
  draw_box_outline(frame, 170 - 20, 170 + 20, 115, 133, FG_COLOR);
  render_icon(170-8, 116, ICON_DISK);
  #endif

  return (selector == GBALdSetLoadP) ? msgs[lang_id][MSG_LOADER_LOADP_I0 + data->sram_load_type] :
         (selector == GBALdSetSaveP) ? msgs[lang_id][MSG_LOADER_SAVEP_I0 + data->sram_save_type] :
         (selector == GBALdSetCheats && !enable_cheats) ? msgs[lang_id][MSG_CHEATSDIS_I] :
         (selector == GBALdSetCheats && data->cheats_error == CheatHook) ? "Cheat needs a ROM hook" :
         (selector == GBALdSetCheats && data->cheats_error == CheatROMPatch) ? "ROM cheat unsupported" :
         (selector == GBALdSetCheats && data->cheats_error) ? "Invalid or unsupported cheat file" :
         (selector == GBALdSetCheats && !data->cheats_found) ? msgs[lang_id][MSG_CHEATSNOA_I] :
         (selector == GBALdRemember) ? msgs[lang_id][MSG_REMEMB_I] : NULL;
}

#ifndef SUPERCHIS_IO
void render_gba_load_popup(volatile uint8_t *frame) {
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);
  draw_text_ovf("⯇", frame, 10, 23, 64);
  draw_rightj_text("⯈", frame, SCREEN_WIDTH - 10, 23);

  const t_load_gba_info *info = &spop.p.load.i;
  const t_patch *p = get_game_patch(info);
  bool menu_nor_only = false;
  #ifdef SUPPORT_NORGAMES
  if (spop.submenu != GbaLoadPopLoadS)
    menu_nor_only = ingame_menu_avail_flash(info) && !ingame_menu_avail_sdram(info);
  #endif
  const char *ht = NULL;
  switch (spop.submenu) {
  case GbaLoadPopInfo:
    render_gbarom_info(frame, info->romfn, is_superfw(&info->romh), info->gcode,
                       info->romh.version, p ? p->save_mode : -1);
    #ifdef SUPPORT_NORGAMES
    if (menu_nor_only)
      draw_central_text_ovf(msgs[lang_id][MSG_IGM_NOR_INFO], frame, SCREEN_WIDTH/2, 116, SCREEN_WIDTH - 20);
    #endif
    draw_central_text(msgs[lang_id][MSG_LOAD_GBA], frame, 120, 134);
    break;
  case GbaLoadPopLoadS:
    ht = render_gbarom_loading(frame, &spop.p.load.l, info->rtc_patch_enabled, spop.selector);
    break;
  case GbaLoadPopPatch:
    ht = render_gbarom_patching(frame, info, spop.selector, menu_nor_only);
    break;
  };

  // Show some help if necessary
  if (ht) {
    unsigned twidth = font_width(ht);
    if (twidth > SCREEN_WIDTH - 20)
      draw_text_ovf_rotate(ht, frame, 10, 137, SCREEN_WIDTH - 20, &spop.anim);
    else
      draw_central_text_ovf(ht, frame, SCREEN_WIDTH/2, 137, SCREEN_WIDTH - 20);
  }

  if (spop.submenu != GbaLoadPopInfo) {
    const unsigned offy = 43;
    for (unsigned i = 8; i < 232; i += 16) {
      render_icon_trans(i, offy + 0 + spop.selector * 18, 63);
      render_icon_trans(i, offy + 2 + spop.selector * 18, 63);
    }
  }
}
#endif

void render_filemgr(volatile uint8_t *frame) {


  t_centry *e = sdr_state->filefilter[smenu.browser.selector];
  const char *bn = file_basename(e->fname);

  #ifdef SUPERCHIS_IO
  draw_text_ovf_rotate(bn,frame,24,48,192,&spop.anim);
  #else
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);
  unsigned twidth = font_width(bn);
  if (twidth > SCREEN_WIDTH - 20)
    draw_text_ovf_rotate(bn, frame, 10, 32, SCREEN_WIDTH - 20, &spop.anim);
  else
    draw_central_text_ovf(bn, frame, SCREEN_WIDTH/2, 32, SCREEN_WIDTH - 20);

  #endif
  #ifdef SUPERCHIS_IO
  const unsigned labels[] = {MSG_FMGR_DEL, (e->attr & AM_HID) ? MSG_FMGR_UNHIDE : MSG_FMGR_HIDE, MSG_NOR_WRITE};
  for (unsigned i=0; i<FiMgrCNT; ++i) {
    unsigned y = 74 + i*XmbRowStep;
    if (i == spop.selector) xmb_center_selection(msgs[lang_id][labels[i]],y);
    draw_central_text_ovf(msgs[lang_id][labels[i]],frame,120,y,188);
  }
  #else
  for (unsigned i = 0; i < FiMgrCNT; i++)
    draw_button_box(frame, 20, 220, 60 + i*30, 80 + i*30, i == spop.selector);

  draw_central_text(msgs[lang_id][MSG_FMGR_DEL], frame, 120, 62 + 30*FiMgrDelete);
  draw_central_text(msgs[lang_id][(e->attr & AM_HID) ? MSG_FMGR_UNHIDE : MSG_FMGR_HIDE], frame, 120, 62 + 30*FiMgrHide);

  #ifdef SUPPORT_NORGAMES
  draw_central_text(msgs[lang_id][MSG_NOR_WRITE], frame, 120, 62 + 30*FiMgrWriteNOR);
  #endif
  #endif
}


#if defined(SUPPORT_NORGAMES) && !defined(SUPERCHIS_IO)
void render_gba_norwrite(volatile uint8_t *frame) {
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);

  draw_text_ovf("⯇", frame, 10, 23, 64);
  draw_rightj_text("⯈", frame, SCREEN_WIDTH - 10, 23);

  if (spop.submenu == GbaLoadPopInfo) {
    const t_load_gba_info *info = &spop.p.norwr.i;
    const t_patch *p = get_game_patch(info);
    render_gbarom_info(frame, info->romfn, is_superfw(&info->romh),
                       info->gcode, info->romh.version, p ? p->save_mode : -1);
    draw_central_text(msgs[lang_id][MSG_NOR_WRITE], frame, 120, 134);
  } else {
    const char *ht = render_gbarom_patching(frame, &spop.p.norwr.i, spop.selector, false);
    if (ht) {
      unsigned twidth = font_width(ht);
      if (twidth > SCREEN_WIDTH - 20)
        draw_text_ovf_rotate(ht, frame, 10, 137, SCREEN_WIDTH - 20, &spop.anim);
      else
        draw_central_text_ovf(ht, frame, SCREEN_WIDTH/2, 137, SCREEN_WIDTH - 20);
    }
    const unsigned offy = 43;
    for (unsigned i = 8; i < 232; i += 16) {
      render_icon_trans(i, offy + 0 + spop.selector * 18, 63);
      render_icon_trans(i, offy + 2 + spop.selector * 18, 63);
    }
  }
}

void render_gba_norload(volatile uint8_t *frame) {
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);

  draw_text_ovf("⯇", frame, 10, 23, 64);
  draw_rightj_text("⯈", frame, SCREEN_WIDTH - 10, 23);

  const t_flash_game_entry *e = spop.p.norld.e;
  if (spop.submenu == GbaLoadPopInfo) {
    int save_type = GET_GATTR_SAVEM(e->gattrs);
    char gcode[5] = {
      e->gamecode & 0xFF, (e->gamecode >> 8) & 0xFF, (e->gamecode >> 16) & 0xFF, e->gamecode >> 24, 0
    };
    render_gbarom_info(frame, e->game_name, false, gcode, e->gamever, save_type);
    draw_central_text(msgs[lang_id][MSG_NOR_LAUNCH], frame, 120, 134);
  } else {
    bool rtc_patching = e->gattrs & GATTR_RTC;
    const char *ht = render_gbarom_loading(frame, &spop.p.norld.l, rtc_patching, spop.selector);
    if (ht) {
      unsigned twidth = font_width(ht);
      if (twidth > SCREEN_WIDTH - 20)
        draw_text_ovf_rotate(ht, frame, 10, 137, SCREEN_WIDTH - 20, &spop.anim);
      else
        draw_central_text_ovf(ht, frame, SCREEN_WIDTH/2, 137, SCREEN_WIDTH - 20);
    }
    const unsigned offy = 43;
    for (unsigned i = 8; i < 232; i += 16) {
      render_icon_trans(i, offy + 0 + spop.selector * 18, 63);
      render_icon_trans(i, offy + 2 + spop.selector * 18, 63);
    }
  }
}
#endif

#ifdef SUPERCHIS_IO
static bool xmb_game_popup(void) {
  return spop.pop_num == POPUP_GBA_LOAD || spop.pop_num == POPUP_GBA_NORLOAD ||
         spop.pop_num == POPUP_GBA_NORWRITE;
}

typedef struct {
  unsigned current, mask;
  unsigned label, first_value_message;
} t_xmb_setting;

static t_xmb_setting xmb_game_setting(void) {
  bool tf = spop.pop_num == POPUP_GBA_LOAD;
  unsigned row = spop.selector;
  if (xmb_game_page == XmbGamePatching) {
    const t_load_gba_info *info = tf ? &spop.p.load.i : &spop.p.norwr.i;
    unsigned label = game_patch_label(info,row);
    switch (row) {
    case GBALoadPatch:
      return (t_xmb_setting){info->patch_type,
        (1 << PatchNone) | (1 << PatchHack) |
        (info->patches_datab_found ? 1 << PatchDatabase : 0) |
        (info->patches_cache_found ? 1 << PatchEngine : 0), label, MSG_PATCH_TYPE0};
    case GBASavePatch:
      return (t_xmb_setting){!info->use_dsaving,
        2 | (tf ? dirsav_avail_sdram(info) : dirsav_avail_flash(info)), label, MSG_LOADER_ST0};
    case GBAInGameMen:
      return (t_xmb_setting){info->ingame_menu_enabled,
        1 | (2 * (tf ? ingame_menu_avail_sdram(info) : ingame_menu_avail_flash(info))), label, MSG_KNOB_DISABLED};
    case GBARTCPatch:
      return (t_xmb_setting){info->rtc_patch_enabled, 1 | (2 * rtcemu_avail(info)), label, MSG_KNOB_DISABLED};
    default:
      return (t_xmb_setting){0,0,label,0};
    }
  }

  const t_load_gba_lcfg *cfg = tf ? &spop.p.load.l : &spop.p.norld.l;
  unsigned label = game_loading_label(row);
  bool direct = tf ? spop.p.load.i.use_dsaving : (spop.p.norld.e->gattrs & GATTR_SAVEDS);
  switch (row) {
  case GBALdSetLoadP:
    return (t_xmb_setting){cfg->sram_load_type,
      (1 << SaveLoadReset) | (cfg->savefile_found ? 1 << SaveLoadSav : 0) |
      (direct ? 0 : 1 << SaveLoadDisable), label, MSG_LOADER_LOADP0};
  case GBALdSetSaveP:
    return (t_xmb_setting){cfg->sram_save_type, direct ? 1 << SaveDirect : (1 << SaveCNT)-1, label, MSG_LOADER_SAVEP0};
  case GBALdSetCheats: {
    bool menu = tf ? spop.p.load.i.ingame_menu_enabled : (spop.p.norld.e->gattrs & GATTR_IGM);
    return (t_xmb_setting){cfg->use_cheats, 1 | (2 * (menu && cfg->cheats_found && enable_cheats)), label, MSG_KNOB_DISABLED};
  }
  default:
    return (t_xmb_setting){0,0,label,0};
  }
}

static bool xmb_game_adjustable(void) {
  unsigned mask = xmb_game_setting().mask;
  return (mask & (mask-1)) != 0;
}

static void render_xmb_game(volatile uint8_t *frame) {
  bool write = spop.pop_num == POPUP_GBA_NORWRITE;
  bool tf = spop.pop_num == POPUP_GBA_LOAD;
  const t_load_gba_info *info = tf ? &spop.p.load.i : write ? &spop.p.norwr.i : NULL;
  const t_flash_game_entry *entry = info ? NULL : spop.p.norld.e;
  bool nor_only = tf && (xmb_game_page == XmbGameActions || xmb_game_page == XmbGamePatching) &&
                  ingame_menu_avail_flash(info) && !ingame_menu_avail_sdram(info);
  const char *help = NULL;
  switch (xmb_game_page) {
  case XmbGameDetails:
    if (info) {
      const t_patch *patch = get_game_patch(info);
      render_gbarom_info(frame, info->romfn, is_superfw(&info->romh), info->gcode,
                         info->romh.version, patch ? patch->save_mode : -1);
    } else {
      char code[5];
      memcpy(code, &entry->gamecode, 4);
      code[4] = 0;
      render_gbarom_info(frame, entry->game_name, false, code, entry->gamever, GET_GATTR_SAVEM(entry->gattrs));
    }
    break;
  case XmbGameLoading:
    help = render_gbarom_loading(frame, tf ? &spop.p.load.l : &spop.p.norld.l,
                                 tf ? info->rtc_patch_enabled : (entry->gattrs & GATTR_RTC), spop.selector);
    break;
  case XmbGamePatching:
    help = render_gbarom_patching(frame, info, spop.selector, nor_only);
    break;
  }
  if (xmb_game_value_open) {
    if (!xmb_picker.help) help = NULL;
  } else if ((xmb_game_page == XmbGameLoading && spop.selector != GBALdRemember) ||
             (xmb_game_page == XmbGamePatching && spop.selector != GBAPatchGen))
    help = NULL;
  if (help) {
    dma_memset16(frame+141*240,dup8(BG_COLOR),240*19/2);
    draw_text_ovf_rotate(help,frame,8,143,224,&spop.anim);
  }
}
#endif

void render_popupq(volatile uint8_t *frame, unsigned fcnt) {
  #ifdef SUPERCHIS_IO
  draw_central_text_wrapped(spop.qpop.message,frame,120,26,204);
  #else
  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);

  // Draw question and two buttons
  draw_central_text_wrapped(spop.qpop.message, frame, SCREEN_WIDTH/2, 32, SCREEN_WIDTH - 20);
  #endif

  #ifdef SUPERCHIS_IO
  if (spop.qpop.option) xmb_center_selection(spop.qpop.confirm_button,116);
  else xmb_center_selection(spop.qpop.default_button,92);
  #else
  draw_button_box(frame,20,220,90,110,spop.qpop.option == 0);
  draw_button_box(frame,20,220,120,140,spop.qpop.option != 0);
  #endif

  draw_central_text(spop.qpop.default_button, frame, 120, 92);
  #ifdef SUPERCHIS_IO
  draw_central_text(spop.qpop.confirm_button,frame,120,116);
  #else
  draw_central_text(spop.qpop.confirm_button, frame, 120, 122);
  #endif
}

#ifdef SUPERCHIS_IO
#include "xmb_settings.inc"
#endif

void render_rtcpop(volatile uint8_t *frame) {
  #ifdef SUPERCHIS_IO
  render_xmb_clock(frame);
  #else
  const t_dec_date *v = &spop.rtcpop.val;
  char thour[3] = {'0' + v->hour /10, '0' + v->hour  % 10, 0};
  char tmins[3] = {'0' + v->min  /10, '0' + v->min   % 10, 0};
  char tdays[3] = {'0' + v->day  /10, '0' + v->day   % 10, 0};
  char tmont[3] = {'0' + v->month/10, '0' + v->month % 10, 0};
  char tyear[5] = {'2', '0', '0' + v->year/10, '0' + v->year % 10, 0};

  draw_box_outline(frame, 2, 240-2, 18, 158, FG_COLOR);
  draw_central_text(msgs[lang_id][MSG_DEF_RTCVAL], frame, SCREEN_WIDTH/2, 32);
  draw_central_text(tyear, frame,  60, 70);
  draw_central_text("-",   frame,  80, 70);
  draw_central_text(tmont, frame,  94, 70);
  draw_central_text("-",   frame, 106, 70);
  draw_central_text(tdays, frame, 120, 70);
  draw_central_text(thour, frame, 154, 70);
  draw_central_text(":",   frame, 166, 70);
  draw_central_text(tmins, frame, 180, 70);

  const uint8_t cox[] = {
    60, 94, 120, 154, 180
  };
  draw_central_text("⯅", frame, cox[spop.rtcpop.selector], 54);
  draw_central_text("⯆", frame, cox[spop.rtcpop.selector], 84);
  #endif
}

void render_settings(volatile uint8_t *frame) {
  char tmp[128];
  unsigned baseopt = smenu.set.selector <= 2  ? 0 :
                     smenu.set.selector >= SettMAX - 3 ? SettMAX - 5 :
                     smenu.set.selector - 2;

  #ifndef SUPERCHIS_IO
  if (smenu.set.selector > 2)
    draw_central_text("⯅", frame, 120, 15);
  if (smenu.set.selector < SettSave - 2)
    draw_central_text("⯆", frame, 120, 125);

  #endif
  const unsigned maxrows = 5;
  unsigned optnum = 0, optcnt = 0;
  const unsigned colx = 170;           // Center point for the selection boxes
  #ifdef SUPERCHIS_IO
  const unsigned offy = 55, rowh = 17;
  #else
  const unsigned offy = 29;
  const unsigned rowh = 20;
  #endif

  if (optnum++ >= baseopt && optcnt < maxrows)
    draw_central_text(msgs[lang_id][MSG_SET_TITL1], frame, SCREEN_WIDTH/2, offy + rowh*optcnt++);

  if (optnum++ >= baseopt && optcnt < maxrows) {
    npf_snprintf(tmp, sizeof(tmp), "< %s >", hotkey_list[hotkey_combo].cname);
    draw_text_ovf(msgs[lang_id][MSG_SETT_HOTK], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(tmp, frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_BOOT], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][MSG_BOOT_TYPE0 + boot_bios_splash], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_FASTSD], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][use_slowld ? MSG_KNOB_DISABLED : MSG_KNOB_ENABLED], frame, colx, offy + rowh*optcnt++);
  }

  #ifdef SUPPORT_NORGAMES
  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_VERNOR], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][use_verify_nor ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED], frame, colx, offy + rowh*optcnt++);
  }
  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_SLOWNOR], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][use_slow_nor ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED], frame, colx, offy + rowh*optcnt++);
  }
  #endif

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_FASTEW], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][use_fastew ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_SAVET], frame, 8, offy + rowh*optcnt, 224);

    if (save_path_default == SaveRomName)
      draw_central_text(msgs[lang_id][MSG_NEXTTO_ROM], frame, colx, offy + rowh*optcnt++);
    else {
      npf_snprintf(tmp, sizeof(tmp), "< %s >", save_paths[save_path_default]);
      draw_central_text(tmp, frame, colx, offy + rowh*optcnt++);
    }
  }

  #ifdef SUPPORT_NORGAMES
  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_SAVETX], frame, 8, offy + rowh*optcnt, 224);
    npf_snprintf(tmp, sizeof(tmp), "< %s >", save_paths[save_path_nor_default]);
    draw_central_text(tmp, frame, colx, offy + rowh*optcnt++);
  }
  #endif

  if (optnum++ >= baseopt && optcnt < maxrows) {
    npf_snprintf(tmp, sizeof(tmp), "< %u >", backup_sram_default);
    draw_text_ovf(msgs[lang_id][MSG_SETT_SAVEBK], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(tmp, frame, colx, offy + rowh*optcnt++ );
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_STATET], frame, 8, offy + rowh*optcnt, 224);
    npf_snprintf(tmp, sizeof(tmp), "< %s >", savestates_paths_display[state_path_default]);
    draw_central_text(tmp, frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_SETT_CHTEN], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][enable_cheats ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows)
    draw_central_text(msgs[lang_id][MSG_SET_TITL2], frame, SCREEN_WIDTH/2, offy + rowh*optcnt++);

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_DEFS_PATCH], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(patch_option_name(patcher_default), frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_LOADER_MENU], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][MSG_KNOB_DISABLED + ingamemenu_default], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_LOADER_RTCE], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][MSG_KNOB_DISABLED + rtcpatch_default], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    t_dec_date d;
    timestamp2date(rtcvalue_default, &d);
    npf_snprintf(tmp, sizeof(tmp), "20%02d/%02d/%02d %02d:%02d",
      d.year, d.month, d.day, d.hour, d.min);
    draw_text_ovf(msgs[lang_id][MSG_DEF_RTCVAL], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(tmp, frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    unsigned spdmsg = rtcspeed_default ? (MSG_RTC_SPD0 + rtcspeed_default - 1) :
                                          MSG_STILLRTC;
    npf_snprintf(tmp, sizeof(tmp), "< %s >", msgs[lang_id][spdmsg]);
    draw_text_ovf(msgs[lang_id][MSG_DEF_SPEED], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(tmp, frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_LOADER_LOADP], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][MSG_DEF_LOADP0 + (autoload_default ^ 1)], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_LOADER_SAVEP], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][autosave_default ? MSG_DEF_SAVEP0 : MSG_DEF_SAVEP1], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    draw_text_ovf(msgs[lang_id][MSG_LOADER_PREFDS], frame, 8, offy + rowh*optcnt, 224);
    draw_central_text(msgs[lang_id][autosave_prefer_ds ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED], frame, colx, offy + rowh*optcnt++);
  }

  if (optnum++ >= baseopt && optcnt < maxrows) {
    #ifdef SUPERCHIS_IO
    draw_button_box(frame, 20, 220, offy+4*rowh, offy+5*rowh, smenu.set.selector == SettSave);
    draw_central_text(msgs[lang_id][MSG_UIS_SAVE], frame, 132, offy+4*rowh+1);
    #else
    draw_button_box(frame, 20, 220, 112, 132, smenu.set.selector == SettSave);
    draw_central_text(msgs[lang_id][MSG_UIS_SAVE], frame, 132, 114);
    #endif
  }

  // Render bar below for help messge
  dma_memset16(&frame[240*140], dup8(FG_COLOR), 240*20/2);

  if (smenu.set.selector == SettSaveLoc) {
    if (save_path_default == SaveRomName)
      draw_text_ovf_rotate(msgs[lang_id][MSG_SAVE_TYPE_NR], frame, 4, SCREEN_HEIGHT - 18, 232, &smenu.anim_state);
    else {
      npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][MSG_SAVE_TYPE_PT], save_paths[save_path_default]);
      draw_text_ovf_rotate(tmp, frame, 4, SCREEN_HEIGHT - 18, 232, &smenu.anim_state);
    }
  }
  else if (smenu.set.selector == SettStateLoc) {
    npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][MSG_STATE_TYPE_PT], savestates_paths[state_path_default]);
    draw_text_ovf_rotate(tmp, frame, 4, SCREEN_HEIGHT - 18, 232, &smenu.anim_state);
  }
  #ifdef SUPPORT_NORGAMES
  else if (smenu.set.selector == SettSaveLocNOR) {
    npf_snprintf(tmp, sizeof(tmp), msgs[lang_id][MSG_SAVE_TYPE_PTX], save_paths[save_path_nor_default]);
    draw_text_ovf_rotate(tmp, frame, 4, SCREEN_HEIGHT - 18, 232, &smenu.anim_state);
  }
  #endif
  else {
    unsigned help_msg = smenu.set.selector == SettBootType ? MSG_BOOT_TYPE_I0 + boot_bios_splash :
                        smenu.set.selector == SettSaveBkp  ? MSG_BACKUP_I :
                        smenu.set.selector == SettFastSD   ? MSG_FASTSD_I :
                        smenu.set.selector == SettFastEWRAM? MSG_FASTEW_I :
                        smenu.set.selector == DefsPatchEng ? MSG_PATCH_TYPE_I0 + patcher_default :
                        smenu.set.selector == DefsLoadPol  ? MSG_DEF_LOADP_I0 + (autoload_default ^ 1) :
                        smenu.set.selector == DefsSavePol  ? MSG_DEF_SAVEP_I0 + (autosave_default ^ 1) :
                        smenu.set.selector == DefsPrefDS   ? MSG_LOADER_PREFDSI :
                        #ifdef SUPPORT_NORGAMES
                        smenu.set.selector == SettVerifyNOR ? MSG_VERNOR_I :
                        smenu.set.selector == SettSlowNOR   ? MSG_SLOWNOR_I :
                        #endif
                        MSG_EMPTY;
    draw_text_ovf_rotate(msgs[lang_id][help_msg], frame, 4, SCREEN_HEIGHT - 18, 232, &smenu.anim_state);
  }

  if (smenu.set.selector != SettSave)
#ifdef SUPERCHIS_IO
    xmb_selection(4,236,offy + (smenu.set.selector - baseopt) * rowh);
#else
    for (unsigned i = 0; i < 240; i += 16)
      render_icon_trans(i, offy + (smenu.set.selector - baseopt) * rowh, 63);
#endif
}

void render_ui_settings(volatile uint8_t *frame) {
  #ifdef SUPERCHIS_IO
  const unsigned top=55, step=17;
  #else
  const unsigned top=22, step=20;
  #endif
  const unsigned colx = 170;
  char tmpbuf[64];
  npf_snprintf(tmpbuf, sizeof(tmpbuf), "< %u >", menu_theme + 1U);
  draw_text_ovf(msgs[lang_id][MSG_UIS_THEME], frame, 8, top, 224);
  draw_central_text(tmpbuf, frame, colx, top );

  npf_snprintf(tmpbuf, sizeof(tmpbuf), "< %s >", msgs[lang_id][MSG_LANG_NAME]);
  draw_text_ovf(msgs[lang_id][MSG_UIS_LANG], frame, 8, top + 1*step, 224);
  draw_central_text(tmpbuf, frame, colx, top + 1*step );

  draw_text_ovf(msgs[lang_id][MSG_UIS_RECNT], frame, 8, top + 2*step, 224);
  draw_central_text(msgs[lang_id][recent_menu ? MSG_KNOB_ENABLED : MSG_KNOB_DISABLED], frame, colx, top + 2*step );

  npf_snprintf(tmpbuf, sizeof(tmpbuf), "< %s >", msgs[lang_id][MSG_UIS_SPD0 + anim_speed]);
  draw_text_ovf(msgs[lang_id][MSG_UIS_ANSPD], frame, 8, top + 3*step, 224);
  draw_central_text(tmpbuf, frame, colx, top + 3*step );

  draw_text_ovf(msgs[lang_id][MSG_UIS_BHID], frame, 8, top + 4*step, 224);
  draw_central_text(msgs[lang_id][hide_hidden ? MSG_KNOB_DISABLED : MSG_KNOB_ENABLED], frame, colx, top + 4*step );

  if (smenu.uiset.selector != UiSetSave)
#ifdef SUPERCHIS_IO
    xmb_selection(4,236,top + smenu.uiset.selector * step);
#else
    for (unsigned i = 0; i < 240; i += 16)
      render_icon_trans(i, top + smenu.uiset.selector * step, 63);
#endif

  #ifdef SUPERCHIS_IO
  draw_button_box(frame, 20, 220, top+5*step, top+6*step, smenu.uiset.selector == UiSetSave);
  draw_central_text(msgs[lang_id][MSG_UIS_SAVE], frame, 120, top+5*step+1);
  #else
  draw_button_box(frame, 20, 220, 132, 152, smenu.uiset.selector == UiSetSave);
  draw_central_text(msgs[lang_id][MSG_UIS_SAVE], frame, 120, 134);
  #endif
}

void render_info(volatile uint8_t *frame) {
  uint32_t vmaj = VERSION_WORD >> 16;
  uint32_t vmin = VERSION_WORD & 0xFFFF;
  uint32_t gitver = VERSION_SLUG_WORD;
  char tmp[64], tmp2[32];

  init_logo_palette(&MEM_PALETTE[1]);
  #ifdef SUPERCHIS_IO
  render_logo((uint16_t*)frame, SCREEN_WIDTH/2+xmb_page_x, 56, 2);
  #else
  render_logo((uint16_t*)frame, SCREEN_WIDTH/2, 40, 4);
  #endif

  switch (smenu.info.selector) {
  case 0:
    draw_central_text("by davidgf", frame, 120, 70);
    npf_snprintf(tmp, sizeof(tmp), "Version %lu.%lu (%08lx)", vmaj, vmin, gitver);
    draw_central_text(tmp, frame, 120, 95);
    draw_central_text(FW_FLAVOUR " variant", frame, 120, 114);
    break;
  case 1:
    draw_central_text("Flash info", frame, 120, 70);
    npf_snprintf(tmp, sizeof(tmp), "Dev ID: %08lx", flashinfo.deviceid);
    draw_central_text(tmp, frame, 120, 95);
    if (flashinfo.size && flashinfo.blksize && flashinfo.blkcount) {
      human_size_kb(tmp2, sizeof(tmp2), flashinfo.size >> 10);
      npf_snprintf(tmp, sizeof(tmp), "%s [%lu * %lu]", tmp2, flashinfo.blksize, flashinfo.blkcount);
      if (flashinfo.regioncnt != 1)
        strcat(tmp, " !");
      draw_central_text(tmp, frame, 120, 115);
    } else {
      npf_snprintf(tmp, sizeof(tmp), "No CFI! (hardwired %dKiB)", FW_MAX_SIZE_KB);
      draw_central_text(tmp, frame, 120, 115);
    }
    break;
  case 2:
    draw_central_text(msgs[lang_id][MSG_DBPINFO], frame, 120, 70);
    npf_snprintf(tmp, sizeof(tmp), "%s - %s", pdbinfo.version, pdbinfo.date);
    draw_central_text(tmp, frame, 120, 90);
    npf_snprintf(tmp, sizeof(tmp), "Game count: %lu", pdbinfo.patch_count);
    draw_central_text(tmp, frame, 120, 110);
    break;
  case 3:
    npf_snprintf(tmp, sizeof(tmp), "SD Card ID: %02x | %04x", sd_info.manufacturer, sd_info.oemid);
    draw_central_text(tmp, frame, 120, 70);
    human_size_kb(tmp2, sizeof(tmp2), sd_info.block_cnt / 2);
    npf_snprintf(tmp, sizeof(tmp), "Type: %s  Size: %s", sd_info.sdhc ? "SDHC" : "SDSC", tmp2);
    draw_central_text(tmp, frame, 120, 90);
    npf_snprintf(tmp, sizeof(tmp), "Info: %c%c%c%c%c (%d/%d)",
      sd_info.prodname[0] ?: '#', sd_info.prodname[1] ?: '#',
      sd_info.prodname[2] ?: '#', sd_info.prodname[3] ?: '#',
      sd_info.prodname[4] ?: '#', 2000 + sd_info.year, sd_info.month);
    draw_central_text(tmp, frame, 120, 110);
    break;
  }

  #ifndef SUPERCHIS_IO
  dma_memset16(&frame[141*SCREEN_WIDTH],dup8(FG_COLOR),SCREEN_WIDTH*19/2);
  draw_text_ovf_rotate(msgs[lang_id][enable_flashing ? MSG_FWUP_ENABLED : MSG_FWUP_HOTKEY],
                       frame,4,141,SCREEN_WIDTH-8,&smenu.anim_state);
  #endif
}

void render_tools(volatile uint8_t *frame) {
  #ifdef SUPERCHIS_IO
  t_xmb_list list=xmb_list_layout(smenu.tools.selector,0,ToolsMAX-1,false);
  for (int i=list.first; i<=list.last; ++i) {
    int y = xmb_row_y(list,i);
    const char *name = msgs[lang_id][MSG_TOOLS0_SDRAM + i];
    char tmpbuf[256];
    name = fit_text_ovf(name,184,tmpbuf);
    if (i == smenu.tools.selector) orbit_row_band(frame,y,18,OrbitInner);
    xmb_draw_row(frame,name,28,y,216,true,false);
  }
  #else
  const unsigned top=26, step=22;
  for (int i = 0; i < ToolsMAX; i++)
    draw_text_ovf(msgs[lang_id][MSG_TOOLS0_SDRAM + i], frame, 22, top + step * i, 144);
  int selected_y = top + step * smenu.tools.selector;
  smenu.anim_state = (smenu.anim_state + 1) & 255;
  draw_central_text("▸", frame, 11 + (smenu.anim_state >> 6), selected_y);
  for (unsigned i = 0; i < 240; i += 16)
    render_icon_trans(i, selected_y, 63);
#endif
}

void reload_theme(unsigned thnum) {
  // Palette 0..15 contains the main menu template colors
  MEM_PALETTE[FG_COLOR] = themes[thnum].fg_color;
  MEM_PALETTE[BG_COLOR] = themes[thnum].bg_color;
  MEM_PALETTE[FT_COLOR] = themes[thnum].ft_color;
  MEM_PALETTE[HI_COLOR] = themes[thnum].hi_color;
  #ifdef SUPERCHIS_IO
  MEM_PALETTE[20]=RGB2GBA(0x50ffef);
  MEM_PALETTE[29]=RGB2GBA(0x041021);
  MEM_PALETTE[30]=RGB2GBA(0xffac50);
  MEM_PALETTE[31]=RGB2GBA(0x183d60);
  MEM_PALETTE[21]=RGB2GBA(0xffffff);
  MEM_PALETTE[22]=RGB2GBA(0xe0f0ff);
  MEM_PALETTE[OrbitMuted]=RGB2GBA(0x81b2d7);
  if (!thnum)
    MEM_PALETTE[FG_COLOR]=RGB2GBA(0x3185a0);
  #endif
  // In-game menu palette
  MEM_PALETTE[IGM_PAL_FG] = themes[thnum].fg_color;
  MEM_PALETTE[IGM_PAL_BG] = themes[thnum].bg_color;
  MEM_PALETTE[IGM_PAL_HI] = themes[thnum].ft_color;
  MEM_PALETTE[IGM_PAL_SH] = themes[thnum].sh_color;
  MEM_PALETTE[IGM_PAL_BL] = themes[thnum].hi_blend;

  // Palette entries for icons and other objects
  MEM_PALETTE[256 + SEL_COLOR] = themes[thnum].hi_blend;
}

static const struct {
  const t_mrender_fn render;
  const int max_submenu;
} popup_windows[] = {
  #ifdef SUPERCHIS_IO
  { render_xmb_game,       1 },
  #else
  { render_gba_load_popup, GbaLoadCNT },
  #endif
  { render_sav_menu_popup, 1 },
  { render_fw_flash_popup, 1 },
  { render_filemgr,        1 },
  #ifdef SUPPORT_NORGAMES
  #ifdef SUPERCHIS_IO
  { render_xmb_game,       1 },
  { render_xmb_game,       1 },
  #else
  { render_gba_norwrite,   GbaNorWrCNT },
  { render_gba_norload,    GbaNorLoadCNT },
  #endif
  #endif
};

#ifdef SUPERCHIS_IO
#include "orbit.inc"

static void xmb_draw_tab(volatile uint8_t *frame) {
  static const t_mrender_fn renderfns[] = {
    NULL, NULL, NULL, render_xmb_system, render_xmb_system,
    render_tools, render_info,
  };
  if (smenu.menu_tab==MENUTAB_SYS) orbit_categories(frame);
  else if (xmb_game_popup()) render_xmb_game(frame);
  else renderfns[smenu.menu_tab](frame);
}

static void xmb_set_view(t_xmb_view view) {
  smenu.menu_tab = view.tab;
  xmb_game_page = view.page;
  xmb_game_action = view.action;
  spop.selector = view.selector;
  if (xmb_game_popup()) spop.anim = view.anim;
  else smenu.anim_state = view.anim;
  orbit_layout();
}

static void xmb_draw_transition(volatile uint8_t *frame) {
  t_xmb_view current = xmb_current_view();
  unsigned first_icon = objnum;
  xmb_page_x = xmb_page_motion.direction*(xmb_page_motion.remaining-SCREEN_WIDTH);
  xmb_set_view(xmb_page_motion.previous);
  xmb_draw_tab(frame);
  xmb_slide_icons(first_icon);
  first_icon = objnum;
  xmb_page_x = xmb_page_motion.direction*xmb_page_motion.remaining;
  xmb_set_view(current);
  xmb_goal.y = 0;
  xmb_draw_tab(frame);
  xmb_slide_icons(first_icon);
  xmb_page_x = 0;
}
#endif

// Renders the menu. Arg0 represents the frame count difference with the
// previous rendered frame (for animations and similar stuff).
void menu_render(unsigned fcnt) {
  objnum = 0;
  volatile uint8_t *frame = &MEM_VRAM_U8[0xA000*framen];

#ifdef SUPERCHIS_IO
  xmb_goal.y = 0;
  xmb_value_motion.anim += fcnt*animspd_lut[anim_speed];
  orbit_layout();
  if (xmb_page_motion.remaining) xmb_advance_page(fcnt);
  // 候选面板展开后，两个后台页分别保留静止行。当前行的跑马灯仍逐帧绘制。
  bool stationary = xmb_game_popup() && xmb_picker_open() && !xmb_picker.help &&
                    !orbit_turn && !xmb_scroll.offset && !xmb_page_motion.remaining;
  if (!stationary || !xmb_picker.phase) xmb_saved_rows = 0;
  xmb_reuse_options = (xmb_saved_rows & (1u << framen)) != 0;
  if (!orbit_draw(frame,fcnt)) {
    xmb_saved_rows = 0;
    xmb_focus.y = 0;
    goto alerts;
  }
  if (stationary) xmb_saved_rows |= 1u << framen;
  orbit_page(frame);
  if (!xmb_game_popup() && xmb_picker_open() && !spop.qpop.message) {
    orbit_system_choices(frame,fcnt);
    goto alerts;
  }
#else
  // Render the tab menu on top (rows 0..15), highlighting the selected option
  dma_memset16(&frame[0], dup8(FG_COLOR), SCREEN_WIDTH*16/2);

  // Render icon bar
  int mintab = (recent_menu && smenu.recent.maxentries) ? MENUTAB_RECENT : MENUTAB_ROMBROWSE;
  for (unsigned i = mintab; i < MENUTAB_MAX; i++)
    if (i == smenu.menu_tab)
      render_icon((i - mintab)*16, 0, i + ICON_RECENT);
    else
      render_icon_trans((i - mintab)*16, 0, i + ICON_RECENT);

  // Render the main area
  dma_memset16(&frame[16*SCREEN_WIDTH], dup8(BG_COLOR), SCREEN_WIDTH*(SCREEN_HEIGHT-16) / 2);

#endif

  #ifdef SUPERCHIS_IO
  if (xmb_page_motion.remaining)
    xmb_draw_transition(frame);
  else
  #endif
  if (spop.qpop.message)
    render_popupq(frame, fcnt);
  else if (spop.rtcpop.callback)
    render_rtcpop(frame);
  else {
    if (spop.pop_num) {
      popup_windows[spop.pop_num - 1].render(frame);
      spop.anim += fcnt * animspd_lut[anim_speed];
    } else {
      #ifdef SUPERCHIS_IO
      xmb_draw_tab(frame);
      #else
      static const t_mrender_fn renderfns[] = {
        render_recent, render_browser,
        #ifdef SUPPORT_NORGAMES
        render_flashbrowser,
        #endif
        render_settings,
        render_ui_settings,
        render_tools,
        render_info,
      };
      renderfns[smenu.menu_tab](frame);
      #endif
      smenu.anim_state += fcnt * animspd_lut[anim_speed];
    }
  }

  #ifdef SUPERCHIS_IO
  if (!spop.qpop.message && xmb_game_popup()) xmb_render_picker(frame,fcnt);
  xmb_draw_focus(frame);
alerts:
  #endif

  // Render popup window. Use windowing to ensure the pop up is not covered by OBJs.
  if (spop.alert_msg) {
    draw_box_full(frame, 15, 227, SCREEN_HEIGHT / 2 - 20, SCREEN_HEIGHT / 2 + 20, FG_COLOR, HI_COLOR);
    draw_central_text(spop.alert_msg, frame, SCREEN_WIDTH / 2, SCREEN_HEIGHT / 2 - 8);
    REG_WIN0H = 226 | (14 << 8);
    REG_WIN0V = (SCREEN_HEIGHT / 2 + 20) | ((SCREEN_HEIGHT / 2 - 20) << 8);
  } else {
    REG_WIN0H = 0;
    REG_WIN0V = 0;
  }
}

void menu_flip() {
  #ifdef SUPERCHIS_IO
  orbit_palette(orbit_phase/3);
  #endif
  dma_memset16(&MEM_OAM[objnum*4], 0, 256 - objnum*2);  // 清除未使用的对象
  for (unsigned i = 0; i < objnum; i++) {
    const t_oamobj *obj = &fobjs[i];
    unsigned attr0 = obj->y | 0x2000;
    unsigned attr1 = obj->x | 0x4000;
    MEM_OAM[i*4+0] = attr0;
    MEM_OAM[i*4+1] = attr1;
    MEM_OAM[i*4+2] = obj->tn + 512;
  }
  REG_DISPCNT = (REG_DISPCNT & ~0x10) | (framen << 4);
  framen ^= 1;
}

void menu_init(int sram_testres) {
  // Reset to ROM browser and SD card root.
  memset(&smenu, 0, sizeof(smenu));
  memset(&spop, 0, sizeof(spop));

  // Reset the file browser as well.
  strcpy(smenu.browser.cpath, "/");
  browser_reload();
  flashbrowser_reload();

  // Load recent ROMs (we could disable this for speed)
  recent_reload();

  reload_theme(menu_theme);

  smenu.menu_tab = (recent_menu && smenu.recent.maxentries) ? MENUTAB_RECENT : MENUTAB_ROMBROWSE;

  #ifdef SUPERCHIS_IO
  // 资源表及 ORBT 位于 SDRAM 高半区，读取期间使用完整 SDRAM 映射。
  set_supercard_mode(MAPPED_SDRAM, true, false);
  skin = get_vfile_ptr("ORBT");
  dma_memcpy32(xmb_tab_names,skin->tab_names,sizeof(xmb_tab_names)/4);
  memcpy(logo_img,skin->info_logo,sizeof(logo_img));
  dma_memcpy16(MEM_VRAM_OBJS, skin->icons, sizeof(skin->icons)/2);
  dma_memcpy16(&MEM_PALETTE[256], skin->objpal, 64);
  dma_memcpy16(&MEM_PALETTE[32], skin->bgpal, 192);
  dma_memcpy16(&MEM_PALETTE[224],skin->drum_colors,32);
  xmb_audio_init(get_vfile_ptr("ORBA"));
  set_supercard_mode(MAPPED_SDRAM, true, true);
  xmb_clock_start = frame_count;
  orbit_phase = orbit_dim = 0;
  orbit_source = smenu.menu_tab;
  orbit_front = orbit_source;
  orbit_turn = 0;
  orbit_init_wheel();
  orbit_category = MENUTAB_SETTINGS;
  orbit_via_sys = false;
  orbit_sheet = false;
  orbit_offset = orbit_speed = orbit_target = 0;
  memset(orbit_rows,0,sizeof(orbit_rows));
  xmb_focus.y = 0;
  xmb_scroll_input(0);
  xmb_system_defaults = xmb_system_value_open = xmb_clock_value_open = false;
  xmb_picker.phase = xmb_page_motion.remaining = xmb_value_motion.direction = 0;
  smenu.set.selector = SettHotkey;
  xmb_clock_setting = rtcvalue_default;
  #else
  // Load icons into VRAM
  dma_memcpy16(MEM_VRAM_OBJS, icons_img, sizeof(icons_img) / 2);
  dma_memcpy16(&MEM_PALETTE[256], icons_pal, sizeof(icons_pal) / 2);
  #endif
  // Generate some icons (selector)
  dma_memset16(&MEM_VRAM_OBJS[63 * 256], dup8(SEL_COLOR), 256 / 2);

  // Further setup initial video regs. BG2 is setup in the bootloader already!
  REG_WININ  = 0x0004;     // Only BG2 is enabled in Win0
  REG_WINOUT = 0x0014;     // BG2 and OBJ enabled outside of Win0
  REG_WIN0H = 0;
  REG_WIN0V = 0;
  REG_DISPCNT |= 0x2000;   // Enable window 0

  // Setup alpha blending for the selector knob
  REG_BLDCNT = 0x1F40;
  REG_BLDALPHA = 0x0808;  // 50% alpha

  // If there's a test result to report, create a popup
  if (sram_testres >= 0)
    spop.alert_msg = sram_testres ? msgs[lang_id][MSG_SRAMTST_FAIL] :
                                    msgs[lang_id][MSG_SRAMTST_OK];
}

int movedir_up() {
  char *p = smenu.browser.cpath;
  p = &p[strlen(p)-1];

  if (p != smenu.browser.cpath) {
    do {
      p--;
      if (*p == '/') {
        p[1] = 0;   // Shorten the path here
        return 1;
      }
    } while (p != smenu.browser.cpath);
  }
  return 0;
}

void start_flash_update(const char *fn, unsigned fwsize, bool validate_superfw) {
  // We read the file into SDRAM, apply the update from there.
  FIL fd;
  FRESULT res = f_open(&fd, fn, FA_READ);
  if (res != FR_OK)
    spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRRD];
  else {
    // Loading file...
    spop.p.update.curr_state = FlashingLoading;
    menu_render(1); menu_flip();
    for (unsigned i = 0; i < fwsize; i += 4*1024) {
      UINT rdbytes;
      unsigned tord = fwsize >= i + 4*1024 ? 4*1024 : fwsize - i;
      uint32_t tmp[1024];
      if (FR_OK != f_read(&fd, tmp, tord, &rdbytes) || rdbytes != tord) {
        spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRRD];
        return;
      }
      // Copy (ensure aligned copy!)
      dma_memcpy32(&sdr_state->scratch[i], tmp, 1024);
    }
    spop.p.update.curr_state = FlashingChecking;
    menu_render(1); menu_flip();

    // Now proceed to validate the superfw if necessary.
    if (validate_superfw && !validate_superfw_variant(sdr_state->scratch))
      spop.alert_msg = msgs[lang_id][MSG_FWUP_BADFL];
    else if (validate_superfw && !validate_superfw_checksum(sdr_state->scratch, fwsize))
      spop.alert_msg = msgs[lang_id][MSG_FWUPD_BADCHK];
    else {
      // Can start the flashing!
      spop.p.update.curr_state = FlashingErasing;
      menu_render(1); menu_flip();

      bool erased_ok;
      #ifdef SUPPORT_NORGAMES
      if (flashinfo.blksize)
        erased_ok = flash_erase_sectors(ROM_FLASHFIRMW_ADDR, flashinfo.blksize,
                                        (fwsize + flashinfo.blksize - 1) / flashinfo.blksize);
      else
      #endif
        erased_ok = flash_erase_chip();

      if (!erased_ok)
        spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRCL];
      else {
        spop.p.update.curr_state = FlashingWriting;
        menu_render(1); menu_flip();

        bool programmed_ok;
        #ifdef SUPPORT_NORGAMES
        if (flashinfo.size && flashinfo.blksize && flashinfo.blkcount && flashinfo.blkwrite)
          programmed_ok = flash_program_buffered(ROM_FLASHFIRMW_ADDR, sdr_state->scratch, fwsize, flashinfo.blkwrite);
        else
        #endif
          programmed_ok = flash_program(ROM_FLASHFIRMW_ADDR, sdr_state->scratch, fwsize);

        if (!programmed_ok)
          spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRPG];
        else {
          if (!flash_verify(ROM_FLASHFIRMW_ADDR, sdr_state->scratch, fwsize))
            spop.alert_msg = msgs[lang_id][MSG_FWUP_ERRVR];
          else {
            // Done! Show a pop up, also go up with pop ups too.
            spop.alert_msg = msgs[lang_id][MSG_FWUPD_DONE];
          }
        }
      }
    }
    spop.pop_num = 0;
  }
}

static void keypress_popup_loadgba(unsigned newkeys) {
  const unsigned maxm[] = {
    GBAInfoCNT,
    GBALdSetCNT,
    GBAPatchCNT,
  };
  unsigned maxsel = maxm[(int)spop.submenu];

  const int psel = spop.selector;
#ifdef SUPERCHIS_IO
  if ((newkeys & KEY_BUTTUP) && psel > 0)
    spop.selector--;
  else if ((newkeys & KEY_BUTTDOWN) && psel + 1 < (int)maxsel)
    spop.selector++;
#else
  if (newkeys & KEY_BUTTUP)
    spop.selector += maxsel - 1;
  if (newkeys & KEY_BUTTDOWN)
    spop.selector++;

  // Limit selector to its max value
  spop.selector %= maxsel;
#endif

  if (newkeys & KEY_BUTTLEFT) {
    if (spop.submenu == GbaLoadPopLoadS) {
      if (spop.selector == GBALdSetCheats)
        spop.p.load.l.use_cheats = !spop.p.load.l.use_cheats;
      if (spop.p.load.i.use_dsaving) {
        if (spop.selector == GBALdSetLoadP)
          spop.p.load.l.sram_load_type = (spop.p.load.l.sram_load_type + SaveLoadDSCNT - 1) % SaveLoadDSCNT;
      } else {
        if (spop.selector == GBALdSetLoadP)
          spop.p.load.l.sram_load_type = (spop.p.load.l.sram_load_type + SaveLoadCNT - 1) % SaveLoadCNT;
        else if (spop.selector == GBALdSetSaveP)
          spop.p.load.l.sram_save_type = (spop.p.load.l.sram_save_type + SaveCNT - 1) % SaveCNT;
      }
    }
    else if (spop.submenu == GbaLoadPopPatch) {
      if (spop.selector == GBALoadPatch)
        spop.p.load.i.patch_type = next_patch_policy(spop.p.load.i.patch_type, false);
      else if (spop.selector == GBAInGameMen)
        spop.p.load.i.ingame_menu_enabled = !spop.p.load.i.ingame_menu_enabled;
      else if (spop.selector == GBASavePatch)
        spop.p.load.i.use_dsaving = !spop.p.load.i.use_dsaving;
      else if (spop.selector == GBARTCPatch)
        spop.p.load.i.rtc_patch_enabled = !spop.p.load.i.rtc_patch_enabled;
    }

    // Handle the different cases where the user attempts to select an invalid option.
    if (!spop.p.load.i.patches_cache_found && spop.p.load.i.patch_type == PatchEngine)
      spop.p.load.i.patch_type = PatchDatabase;  // Might be invalid, handled below.
    if (!spop.p.load.i.patches_datab_found && spop.p.load.i.patch_type == PatchDatabase)
      spop.p.load.i.patch_type = PatchNone;

    if (spop.submenu == GbaLoadPopPatch && spop.selector == GBALoadPatch) {
      load_hack_record(&spop.p.load.i);
      fallback_hack_to_database(&spop.p.load.i);
    }

    if (!dirsav_avail_sdram(&spop.p.load.i))
      spop.p.load.i.use_dsaving = false;

    // DirSav forces automatic saving
    if (spop.p.load.i.use_dsaving)
      spop.p.load.l.sram_save_type = SaveDirect;
    else if (spop.p.load.l.sram_save_type == SaveDirect)
      spop.p.load.l.sram_save_type = autosave_default ? SaveReboot : SaveDisable;

    // If DS is selected, do not allow manual mode.
    if (spop.p.load.l.sram_load_type == SaveLoadDisable && spop.p.load.i.use_dsaving)
      spop.p.load.l.sram_load_type = SaveLoadSav;
    // If no .sav is available, do not allow that option!
    if (spop.p.load.l.sram_load_type == SaveLoadSav && !spop.p.load.l.savefile_found)
      spop.p.load.l.sram_load_type = spop.p.load.i.use_dsaving ? SaveLoadReset : SaveLoadDisable;
  }
  if (newkeys & KEY_BUTTRIGHT) {
    if (spop.submenu == GbaLoadPopLoadS) {
      if (spop.selector == GBALdSetCheats)
        spop.p.load.l.use_cheats = game_option_value(!spop.p.load.l.use_cheats);
      if (spop.p.load.i.use_dsaving) {
        if (spop.selector == GBALdSetLoadP)
          spop.p.load.l.sram_load_type = game_option_value((spop.p.load.l.sram_load_type + 1) % SaveLoadDSCNT);
      } else {
        if (spop.selector == GBALdSetLoadP)
          spop.p.load.l.sram_load_type = game_option_value((spop.p.load.l.sram_load_type + 1) % SaveLoadCNT);
        else if (spop.selector == GBALdSetSaveP)
          spop.p.load.l.sram_save_type = game_option_value((spop.p.load.l.sram_save_type + 1) % SaveCNT);
      }
    }
    else if (spop.submenu == GbaLoadPopPatch) {
      if (spop.selector == GBALoadPatch)
        spop.p.load.i.patch_type = game_option_value(next_patch_policy(spop.p.load.i.patch_type, true));
      else if (spop.selector == GBAInGameMen)
        spop.p.load.i.ingame_menu_enabled = game_option_value(!spop.p.load.i.ingame_menu_enabled);
      else if (spop.selector == GBASavePatch)
        spop.p.load.i.use_dsaving = !game_option_value(spop.p.load.i.use_dsaving);
      else if (spop.selector == GBARTCPatch)
        spop.p.load.i.rtc_patch_enabled = game_option_value(!spop.p.load.i.rtc_patch_enabled);
    }

    // If the database has no entry, then do not let the user select that mode.
    if (!spop.p.load.i.patches_datab_found && spop.p.load.i.patch_type == PatchDatabase)
      spop.p.load.i.patch_type = PatchEngine;  // Might be invalid, handled below.
    if (!spop.p.load.i.patches_cache_found && spop.p.load.i.patch_type == PatchEngine)
      spop.p.load.i.patch_type = PatchNone;

    if (spop.submenu == GbaLoadPopPatch && spop.selector == GBALoadPatch) {
      load_hack_record(&spop.p.load.i);
      fallback_hack_to_database(&spop.p.load.i);
    }

    if (!dirsav_avail_sdram(&spop.p.load.i))
      spop.p.load.i.use_dsaving = false;

    // DirSav forces automatic saving
    if (spop.p.load.i.use_dsaving)
      spop.p.load.l.sram_save_type = SaveDirect;
    else if (spop.p.load.l.sram_save_type == SaveDirect)
      spop.p.load.l.sram_save_type = autosave_default ? SaveReboot : SaveDisable;

    // If DS is selected, do not allow manual mode.
    if (spop.p.load.l.sram_load_type == SaveLoadDisable && spop.p.load.i.use_dsaving)
      spop.p.load.l.sram_load_type = SaveLoadSav;
    // If no .sav is available, do not allow that option!
    if (spop.p.load.l.sram_load_type == SaveLoadSav && !spop.p.load.l.savefile_found)
      spop.p.load.l.sram_load_type = SaveLoadReset;
  }

  // Disable ingame-menu if not available.
  if (!ingame_menu_avail_sdram(&spop.p.load.i))
    spop.p.load.i.ingame_menu_enabled = false;

  // If no RTC patches are available, force them to false.
  if (!rtcemu_avail(&spop.p.load.i))
    spop.p.load.i.rtc_patch_enabled = false;

  // Disable cheat loading if no cheats are avail, or IGM is disabled
  if (!spop.p.load.l.cheats_found || !spop.p.load.i.ingame_menu_enabled)
    spop.p.load.l.use_cheats = false;

  if (newkeys & KEY_BUTTA) {
    if (spop.submenu == GbaLoadPopLoadS && spop.selector == GBALdSetRTC && spop.p.load.i.rtc_patch_enabled) {
      void accept_rtc() {
        spop.p.load.l.rtcval = date2timestamp(&spop.rtcpop.val);
        char path[MAX_FN_LEN];
        rtc_state_path(spop.p.load.i.romfn, path);
        if (!rtc_state_save(path, spop.p.load.l.rtcval, spop.p.load.l.rtcspeed))
          spop.alert_msg = msgs[lang_id][MSG_ERR_SAVEWR];
      }
      if (spop.p.load.i.rtc_patch_enabled) {
        timestamp2date(spop.p.load.l.rtcval, &spop.rtcpop.val);
        spop.rtcpop.callback = accept_rtc;
      }
    }
    else if (spop.submenu == GbaLoadPopPatch && spop.selector == GBAPatchGen) {
      if (spop.p.load.i.patch_type == PatchHack) {
        bool success = load_hack_database(&spop.p.load.i) || spop.p.load.i.patches_datab_found;
        spop.alert_msg = msgs[lang_id][success ? MSG_HACKDB_LOADED : MSG_HACKPATCH_FAIL];
      }
      else {
        bool success = generate_patches_progress(spop.p.load.i.romfn, spop.p.load.i.romfs);
        spop.alert_msg = msgs[lang_id][success ? MSG_PATCHGEN_OK : MSG_ERR_READ];
        spop.p.load.i.patches_cache_found = load_cached_patches(spop.p.load.i.romfn, &spop.p.load.i.patches_cache);
      }
    }
    else if (spop.submenu == GbaLoadPopLoadS && spop.selector == GBALdRemember) {
      // Save settings to disk now!
      t_rom_load_settings ld_sett = {
        .patch_policy = spop.p.load.i.patch_type,
        .use_igm = spop.p.load.i.ingame_menu_enabled,
        .use_rtc = spop.p.load.i.rtc_patch_enabled,
        .use_dsaving = spop.p.load.i.use_dsaving
      };
      t_rom_launch_settings lh_sett = {
        .use_cheats = spop.p.load.l.use_cheats,
        .rtcts = spop.p.load.l.rtcval
      };

      save_rom_settings(spop.p.load.i.romfn, &ld_sett, &lh_sett);
      spop.alert_msg = msgs[lang_id][MSG_REMEMB_CFG_OK];
    }
    else if (GbaLoadPopInfo == spop.submenu) {
      if (!prepare_selected_hack_patches(&spop.p.load.i, true))
        return;
      if (spop.p.load.i.patch_type == PatchHack && spop.p.load.i.patches_hack_found) {
        const t_patch *resolved = get_game_patch(&spop.p.load.i);
        if (resolved && resolved->save_mode == SaveTypeNone) {
          spop.p.load.l.sram_load_type = SaveLoadDisable;
          spop.p.load.l.sram_save_type = SaveDisable;
        }
        else if (spop.p.load.i.use_dsaving) {
          spop.p.load.l.sram_load_type = spop.p.load.l.savefile_found ? SaveLoadSav : SaveLoadReset;
          spop.p.load.l.sram_save_type = SaveDirect;
        }
        else if (spop.p.load.l.sram_save_type == SaveDirect) {
          spop.p.load.l.sram_save_type = autosave_default ? SaveReboot : SaveDisable;
        }
        if (!spop.p.load.i.ingame_menu_enabled)
          spop.p.load.l.use_cheats = false;
      }
      // Insert the ROM into the recent list (or move it around). Flush to disk!
      if (recent_menu)
        insert_recent_flush(spop.p.load.i.romfn, FLAG_RECENT_SD);

      // Honor load.patch_type.
      const t_patch *p = get_game_patch(&spop.p.load.i);
      EnumSavetype st = p ? p->save_mode : SaveTypeNone;

      // Prepare the savegame (load and store stuff, directsave...)
      t_dirsave_info dsinfo;
      unsigned errsave = prepare_savegame(
        spop.p.load.l.sram_load_type, spop.p.load.l.sram_save_type,
        st, &dsinfo, spop.p.load.l.savefn);
      if (errsave) {
        unsigned errmsg = (errsave == ERR_SAVE_BADSAVE)   ? MSG_ERR_SAVERD :
                          (errsave == ERR_SAVE_CANTALLOC) ? MSG_ERR_SAVEPR :
                          (errsave == ERR_SAVE_BADARG)    ? MSG_ERR_SAVEIT :
                                                            MSG_ERR_SAVEWR;
        spop.alert_msg = msgs[lang_id][errmsg];
        return;
      }

      t_rtc_info rtci = {
        .timestamp = spop.p.load.l.rtcval,
        .ts_step = spop.p.load.l.rtcspeed
      };

      unsigned err = load_gba_rom(
        spop.p.load.i.romfn, spop.p.load.i.romfs,
        spop.p.load.l.sram_save_type == SaveDisable ? NULL : spop.p.load.l.savefn, p,
        spop.p.load.l.sram_save_type == SaveDirect ? &dsinfo : NULL,
        spop.p.load.i.ingame_menu_enabled,
        spop.p.load.i.rtc_patch_enabled ? &rtci : NULL,
        spop.p.load.l.use_cheats ? spop.p.load.l.cheats_size : 0,
        GAME_PROGRESS);
      if (err) {
        // Show any errors that might have happened!
        spop.alert_msg = msgs[lang_id][MSG_ERR_READ];
        // TODO: We cannot (in many cases) continue since we trash the SDRAM!
      }
    }
  }

  if (psel != spop.selector)
    spop.anim = 0;
}

static void keypress_popup_savefile(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    spop.selector = MAX(0, spop.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    spop.selector = MIN(SavMAX, spop.selector + 1);

  if (newkeys & KEY_BUTTA) {
    switch (spop.selector) {
    case SaveWrite:
      if (write_save_sram(spop.p.savopt.savfn))
        spop.alert_msg = msgs[lang_id][MSG_SAVOPT_MSG0];
      else
        spop.alert_msg = msgs[lang_id][MSG_SAVOPT_MSG_WERR];
      break;
    case SavLoad:
      if (load_save_sram(spop.p.savopt.savfn))
        spop.alert_msg = msgs[lang_id][MSG_SAVOPT_MSG1];
      else
        spop.alert_msg = msgs[lang_id][MSG_SAVOPT_MSG_RERR];
      break;
    case SavClear:
      if (wipe_sav_file(spop.p.savopt.savfn))
        spop.alert_msg = msgs[lang_id][MSG_SAVOPT_MSG2];
      else
        spop.alert_msg = msgs[lang_id][MSG_SAVOPT_MSG_WERR];
      break;
    case SavQuit:
      spop.pop_num = 0;
      break;
    };
  }
}

static void keypress_popup_flash(unsigned newkeys) {
  if ((curr_pressed_keys() & FLASH_GO_KEYS) == FLASH_GO_KEYS)
    start_flash_update(spop.p.update.fn, spop.p.update.fw_size, spop.p.update.issfw);
}

#ifdef SUPPORT_NORGAMES
static void keypress_popup_norwrite(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    spop.selector = MAX(0, spop.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    spop.selector = MIN(GBAPatchCNT - 1, spop.selector + 1);

  if (spop.submenu == GbaNorWrPatch) {
    if (newkeys & (KEY_BUTTLEFT|KEY_BUTTRIGHT)) {
      if (spop.selector == GBALoadPatch)
        spop.p.norwr.i.patch_type = game_option_value(next_patch_policy(spop.p.norwr.i.patch_type, newkeys & KEY_BUTTRIGHT));
      else if (spop.selector == GBAInGameMen)
        spop.p.norwr.i.ingame_menu_enabled = game_option_value(!spop.p.norwr.i.ingame_menu_enabled);
      else if (spop.selector == GBASavePatch)
        spop.p.norwr.i.use_dsaving = !game_option_value(spop.p.norwr.i.use_dsaving);
      else if (spop.selector == GBARTCPatch)
        spop.p.norwr.i.rtc_patch_enabled = game_option_value(!spop.p.norwr.i.rtc_patch_enabled);
    }

    if (newkeys & KEY_BUTTLEFT) {
      // Handle the different cases where the user attempts to select an invalid option.
      if (!spop.p.norwr.i.patches_cache_found && spop.p.norwr.i.patch_type == PatchEngine)
        spop.p.norwr.i.patch_type = PatchDatabase;  // Might be invalid, handled below.
      if (!spop.p.norwr.i.patches_datab_found && spop.p.norwr.i.patch_type == PatchDatabase)
        spop.p.norwr.i.patch_type = PatchNone;
    }
    if (newkeys & KEY_BUTTRIGHT) {
      // If the database has no entry, then do not let the user select that mode.
      if (!spop.p.norwr.i.patches_datab_found && spop.p.norwr.i.patch_type == PatchDatabase)
        spop.p.norwr.i.patch_type = PatchEngine;  // Might be invalid, handled below.
      if (!spop.p.norwr.i.patches_cache_found && spop.p.norwr.i.patch_type == PatchEngine)
        spop.p.norwr.i.patch_type = PatchNone;
    }

    if ((newkeys & (KEY_BUTTLEFT|KEY_BUTTRIGHT)) && spop.selector == GBALoadPatch) {
      load_hack_record(&spop.p.norwr.i);
      fallback_hack_to_database(&spop.p.norwr.i);
    }

    // Disable certain features (depends on patch types)
    if (!dirsav_avail_flash(&spop.p.norwr.i))
      spop.p.norwr.i.use_dsaving = false;
    if (!ingame_menu_avail_flash(&spop.p.norwr.i))
      spop.p.norwr.i.ingame_menu_enabled = false;
    if (!rtcemu_avail(&spop.p.norwr.i))
      spop.p.norwr.i.rtc_patch_enabled = false;

    if ((newkeys & KEY_BUTTA) && spop.selector == GBAPatchGen) {
      if (spop.p.norwr.i.patch_type == PatchHack) {
        bool success = load_hack_database(&spop.p.norwr.i) || spop.p.norwr.i.patches_datab_found;
        spop.alert_msg = msgs[lang_id][success ? MSG_HACKDB_LOADED : MSG_HACKPATCH_FAIL];
      }
      else {
        bool success = generate_patches_progress(spop.p.norwr.i.romfn, spop.p.norwr.i.romfs);
        spop.alert_msg = msgs[lang_id][success ? MSG_PATCHGEN_OK : MSG_ERR_READ];
        spop.p.norwr.i.patches_cache_found = load_cached_patches(spop.p.norwr.i.romfn, &spop.p.norwr.i.patches_cache);
      }
    }
  } else {
    if (newkeys & KEY_BUTTA) {
      if (!prepare_selected_hack_patches(&spop.p.norwr.i, false))
        return;
      const t_load_gba_info *info = &spop.p.norwr.i;
      const t_patch *p = get_game_patch(info);
      // Check whether we have enough space.
      unsigned image_size = patch_nor_rom_size(info->romfs, p, info->rtc_patch_enabled,
                                                info->ingame_menu_enabled, info->use_dsaving);
      unsigned blkcnt = (image_size + NOR_BLOCK_SIZE - 1) / NOR_BLOCK_SIZE;
      if (smenu.fbrowser.freeblks < blkcnt || smenu.fbrowser.maxentries + 1 >= FLASHG_MAXFN_CNT)
        spop.alert_msg = msgs[lang_id][MSG_ERR_NORSPC];
      else {
        // Allocate the last entry for the new game.
        t_flash_game_entry ne = {
          .gamecode = *(uint32_t*)info->romh.gcode,
          .gamever = info->romh.version,
          .numblks = blkcnt,
          .gattrs = (info->use_dsaving         ? GATTR_SAVEDS : 0) |
                    (info->ingame_menu_enabled ? GATTR_IGM    : 0) |
                    (info->rtc_patch_enabled   ? GATTR_RTC    : 0) |
                    GATTR_SAVEM(p),
          .bnoffset = (uint8_t)(file_basename(info->romfn) - info->romfn),
          .entry_addr = ROM_ENTRYPOINT(info->romh)
        };
        memset(&ne.blkmap, 0, sizeof(ne.blkmap));
        strbcpy(ne.game_name, info->romfn, sizeof(ne.game_name));

        flashmgr_allocate_blocks(ne.blkmap, blkcnt, (t_reg_entry*)&sdr_state->nordata);

        // Go ahead and start the flasher-loader with patching support.
        unsigned errc = flash_gba_nor(info->romfn, info->romfs, &info->romh, p,
                                      info->use_dsaving, info->ingame_menu_enabled,
                                      info->rtc_patch_enabled,
                                      ne.blkmap, loadrom_progress,
                                      sdr_state->scratch, scratch_mem_size);
        if (errc)
          spop.alert_msg = msgs[lang_id][errc == ERR_LOAD_BADROM ? MSG_ERR_READ : MSG_ERR_NORUPD];
        else {
          // Now we can just write the metadata entry!
          memcpy32(&sdr_state->nordata.games[smenu.fbrowser.maxentries], &ne, sizeof(ne));
          sdr_state->nordata.gamecnt++;
          if (!flashmgr_store(ROM_FLASHMETA_ADDR, FLASH_METADATA_SIZE, (t_reg_entry*)&sdr_state->nordata))
            spop.alert_msg = msgs[lang_id][MSG_ERR_NORUPD];
          else {
            spop.alert_msg = msgs[lang_id][MSG_NOR_WROK];
            spop.pop_num = POPUP_NONE;
          }
        }

        flashbrowser_reload();
      }
    }
  }
}

static void keypress_popup_norload(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    spop.selector = MAX(0, spop.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    spop.selector = MIN(GBALdSetCNT - 1, spop.selector + 1);

  const t_flash_game_entry *e = spop.p.norld.e;
  bool uses_dsave = e->gattrs & GATTR_SAVEDS;
  bool uses_igm   = e->gattrs & GATTR_IGM;
  bool uses_rtc   = e->gattrs & GATTR_RTC;

  if (newkeys & KEY_BUTTLEFT) {
    if (spop.submenu == GbaNorLoad) {
      if (spop.selector == GBALdSetCheats)
        spop.p.norld.l.use_cheats = !spop.p.norld.l.use_cheats;
      if (uses_dsave) {
        if (spop.selector == GBALdSetLoadP)
          spop.p.norld.l.sram_load_type = (spop.p.norld.l.sram_load_type + SaveLoadDSCNT - 1) % SaveLoadDSCNT;
      } else {
        if (spop.selector == GBALdSetLoadP)
          spop.p.norld.l.sram_load_type = (spop.p.norld.l.sram_load_type + SaveLoadCNT - 1) % SaveLoadCNT;
        else if (spop.selector == GBALdSetSaveP)
          spop.p.norld.l.sram_save_type = (spop.p.norld.l.sram_save_type + SaveCNT - 1) % SaveCNT;
      }
    }

    // DirSav forces automatic saving
    if (uses_dsave)
      spop.p.norld.l.sram_save_type = SaveDirect;
    else if (spop.p.norld.l.sram_save_type == SaveDirect)
      spop.p.norld.l.sram_save_type = autosave_default ? SaveReboot : SaveDisable;

    // If DS is selected, do not allow manual mode.
    if (spop.p.norld.l.sram_load_type == SaveLoadDisable && uses_dsave)
      spop.p.norld.l.sram_load_type = SaveLoadSav;
    // If no .sav is available, do not allow that option!
    if (spop.p.norld.l.sram_load_type == SaveLoadSav && !spop.p.norld.l.savefile_found)
      spop.p.norld.l.sram_load_type = uses_dsave ? SaveLoadReset : SaveLoadDisable;
  }
  if (newkeys & KEY_BUTTRIGHT) {
    if (spop.submenu == GbaNorLoad) {
      if (spop.selector == GBALdSetCheats)
        spop.p.norld.l.use_cheats = game_option_value(!spop.p.norld.l.use_cheats);
      if (uses_dsave) {
        if (spop.selector == GBALdSetLoadP)
          spop.p.norld.l.sram_load_type = game_option_value((spop.p.norld.l.sram_load_type + 1) % SaveLoadDSCNT);
      } else {
        if (spop.selector == GBALdSetLoadP)
          spop.p.norld.l.sram_load_type = game_option_value((spop.p.norld.l.sram_load_type + 1) % SaveLoadCNT);
        else if (spop.selector == GBALdSetSaveP)
          spop.p.norld.l.sram_save_type = game_option_value((spop.p.norld.l.sram_save_type + 1) % SaveCNT);
      }
    }

    // DirSav forces automatic saving
    if (uses_dsave)
      spop.p.norld.l.sram_save_type = SaveDirect;
    else if (spop.p.norld.l.sram_save_type == SaveDirect)
      spop.p.norld.l.sram_save_type = autosave_default ? SaveReboot : SaveDisable;

    // If DS is selected, do not allow manual mode.
    if (spop.p.norld.l.sram_load_type == SaveLoadDisable && uses_dsave)
      spop.p.norld.l.sram_load_type = SaveLoadSav;
    // If no .sav is available, do not allow that option!
    if (spop.p.norld.l.sram_load_type == SaveLoadSav && !spop.p.norld.l.savefile_found)
      spop.p.norld.l.sram_load_type = SaveLoadReset;
  }

  // Disable cheat loading if no cheats are avail, or IGM is disabled
  if (!spop.p.norld.l.cheats_found || !uses_igm)
    spop.p.norld.l.use_cheats = false;

  if (newkeys & KEY_BUTTA) {
    if (spop.submenu == GbaLoadPopInfo) {
      const int stype = GET_GATTR_SAVEM(e->gattrs);
      const EnumSavetype st = stype < 0 ? SaveTypeNone : stype;
      bool uses_dsave = e->gattrs & GATTR_SAVEDS;
      bool uses_igm   = e->gattrs & GATTR_IGM;
      bool uses_rtc   = e->gattrs & GATTR_RTC;

      t_dirsave_info dsinfo;
      unsigned errsave = prepare_savegame(
        spop.p.norld.l.sram_load_type, spop.p.norld.l.sram_save_type,
        st, &dsinfo, spop.p.norld.l.savefn);
      if (errsave) {
        unsigned errmsg = (errsave == ERR_SAVE_BADSAVE)   ? MSG_ERR_SAVERD :
                          (errsave == ERR_SAVE_CANTALLOC) ? MSG_ERR_SAVEPR :
                          (errsave == ERR_SAVE_BADARG)    ? MSG_ERR_SAVEIT :
                                                            MSG_ERR_SAVEWR;
        spop.alert_msg = msgs[lang_id][errmsg];
        return;
      }
      t_rtc_info rtci = {
        .timestamp = spop.p.norld.l.rtcval,
        .ts_step = spop.p.norld.l.rtcspeed
      };

      if (recent_menu)
        insert_recent_flush(e->game_name, FLAG_RECENT_NOR);

      unsigned err = launch_gba_nor(
        e->game_name,
        spop.p.norld.l.sram_save_type == SaveDisable ? NULL : spop.p.norld.l.savefn,
        e->blkmap, e->numblks,
        uses_dsave ? &dsinfo : NULL,
        uses_rtc ? &rtci : NULL,
        uses_igm,
        spop.p.norld.l.use_cheats ? spop.p.norld.l.cheats_size : 0);
      if (err) {
        spop.alert_msg = msgs[lang_id][err == ERR_LOAD_BADROM ? MSG_ERR_READ : MSG_HACKPATCH_FAIL];
        return;
      }
    }
    else if (spop.selector == GBALdRemember) {
      // Save settings to disk now!
      t_rom_load_settings ld_sett = {  // Use defaults in case it doesn't really exist
        .patch_policy = patcher_default,
        .use_igm = ingamemenu_default,
        .use_rtc = rtcpatch_default,
        .use_dsaving = autosave_prefer_ds
      };
      t_rom_launch_settings lh_sett = {
        .use_cheats = spop.p.norld.l.use_cheats,
        .rtcts = spop.p.norld.l.rtcval
      };

      // We load the loading settings to ensure we do not overwrite them.
      load_rom_settings(e->game_name, &ld_sett, NULL);
      save_rom_settings(e->game_name, &ld_sett, &lh_sett);
      spop.alert_msg = msgs[lang_id][MSG_REMEMB_CFG_OK];
    }
    else if (spop.selector == GBALdSetRTC) {
      void accept_rtc() {
        spop.p.norld.l.rtcval = date2timestamp(&spop.rtcpop.val);
        char path[MAX_FN_LEN];
        rtc_state_path(e->game_name, path);
        if (!rtc_state_save(path, spop.p.norld.l.rtcval, spop.p.norld.l.rtcspeed))
          spop.alert_msg = msgs[lang_id][MSG_ERR_SAVEWR];
      }
      if (uses_rtc) {
        timestamp2date(spop.p.norld.l.rtcval, &spop.rtcpop.val);
        spop.rtcpop.callback = accept_rtc;
      }
    }
  }
}
#endif

static void keypress_popup_filemgr(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    spop.selector = MAX(0, spop.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    spop.selector = MIN(FiMgrCNT - 1, spop.selector + 1);

  if (newkeys & KEY_BUTTA) {
    t_centry *e = sdr_state->filefilter[smenu.browser.selector];
    switch (spop.selector) {
    case FiMgrDelete:
      {
        void remove_file_action(bool confirm) {
          char tmpfn[MAX_FN_LEN];
          strcpy(tmpfn, smenu.browser.cpath);
          strcat(tmpfn, sdr_state->filefilter[smenu.browser.selector]->fname);

          if (confirm) {
            if (FR_OK != f_unlink(tmpfn))
              spop.alert_msg = msgs[lang_id][MSG_ERR_DELFILE];
            else
              spop.alert_msg = msgs[lang_id][MSG_OK_DELFILE];

            browser_reload();   // Force reload so the file disappears!
          }
        }
        spop.qpop.message = msgs[lang_id][MSG_Q0_DELFILE];
        spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
        spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
        spop.qpop.option = 0;
        spop.qpop.callback = remove_file_action;
        spop.qpop.clear_popup_ok = true;
      }
      break;
    case FiMgrHide:
      {
        char tmpfn[MAX_FN_LEN];
        strcpy(tmpfn, smenu.browser.cpath);
        strcat(tmpfn, sdr_state->filefilter[smenu.browser.selector]->fname);

        if (FR_OK == f_chmod(tmpfn, e->attr ^ AM_HID, AM_HID))
          e->attr ^= AM_HID;
        else
          spop.alert_msg = msgs[lang_id][MSG_ERR_GENERIC];
      }
      spop.pop_num = POPUP_NONE;
      break;

    #ifdef SUPPORT_NORGAMES
    case FiMgrWriteNOR:
      if (e->filesize > MAX_GBA_ROM_SIZE)
        spop.alert_msg = msgs[lang_id][MSG_ERR_TOOBIG];
      else {
        char path[MAX_FN_LEN];
        strcpy(path, smenu.browser.cpath);
        strcat(path, e->fname);

        // Load default loading settings if any.
        t_rom_load_settings ld_sett = {
          .patch_policy = patcher_default,
          .use_igm = ingamemenu_default,
          .use_rtc = rtcpatch_default,
          .use_dsaving = autosave_prefer_ds
        };
        load_rom_settings(path, &ld_sett, NULL);

        if (!prepare_gba_info(&spop.p.norwr.i, &ld_sett, path, e->filesize, false))
          spop.alert_msg = msgs[lang_id][ld_sett.patch_policy == PatchHack ? MSG_HACKPATCH_FAIL : MSG_ERR_READ];
        else {
          spop.pop_num = POPUP_GBA_NORWRITE;
          spop.submenu = GbaLoadPopInfo;
          spop.selector = 0;
          #ifdef SUPERCHIS_IO
          xmb_game_open();
          #endif
        }
      }
      break;
    #endif
    };
  }
}

static void keypress_menu_recent(unsigned newkeys) {
  if (smenu.recent.maxentries) {
    if (newkeys & KEY_BUTTUP)
      smenu.recent.selector = MAX(0, smenu.recent.selector - 1);
    else if (newkeys & KEY_BUTTDOWN)
      smenu.recent.selector = MIN(smenu.recent.maxentries - 1, smenu.recent.selector + 1);
    if (newkeys & KEY_BUTTLEFT) {
      smenu.recent.selector = MAX(0, smenu.recent.selector - RECENT_ROWS);
      smenu.recent.seloff   = MAX(0, smenu.recent.seloff - RECENT_ROWS);
    }
    else if (newkeys & KEY_BUTTRIGHT) {
      smenu.recent.selector = MIN(smenu.recent.maxentries - 1, smenu.recent.selector + RECENT_ROWS);
      smenu.recent.seloff   = MIN(smenu.recent.maxentries - 1, smenu.recent.seloff   + RECENT_ROWS);
    }
    if (newkeys & KEY_BUTTA) {
      t_rentry *e = &sdr_state->rentries[smenu.recent.selector];
      #ifdef SUPPORT_NORGAMES
      if (e->flags & FLAG_RECENT_NOR) {
        // Try to find the ROM in the current flash metadata.
        for (unsigned i = 0; i < sdr_state->nordata.gamecnt; i++) {
          const t_flash_game_entry *fe = &sdr_state->nordata.games[i];
          if (!strcmp(e->fpath, fe->game_name)) {
            browser_open_nor(fe);
            return;
          }
        }
        spop.alert_msg = msgs[lang_id][MSG_ERR_GENERIC];
      }
      else
      #endif
      {
        // stat() the file since we need the size, and validate that it exists!
        FILINFO info;
        FRESULT res = f_stat(e->fpath, &info);
        if (res == FR_OK)
          browser_open(e->fpath, info.fsize);
        else
          spop.alert_msg = msgs[lang_id][MSG_ERR_READ];
      }
    }
    else if (newkeys & KEY_BUTTSEL) {
      void recent_del_cb(bool confirm) {
        if (confirm)
          delete_recent_flush(smenu.recent.selector);
      }
      spop.qpop.message = msgs[lang_id][MSG_Q4_DELREC];
      spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
      spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
      spop.qpop.option = 0;
      spop.qpop.callback = recent_del_cb;
      spop.qpop.clear_popup_ok = false;
    }
  }

  if (smenu.recent.selector < smenu.recent.seloff)
    smenu.recent.seloff = smenu.recent.selector;
  else if (smenu.recent.selector >= smenu.recent.seloff + RECENT_ROWS)
    smenu.recent.seloff = smenu.recent.selector - RECENT_ROWS + 1;
}

static void keypress_menu_browse(unsigned newkeys) {
  if (smenu.browser.dispentries) {
    // Move menu up and down
    if (newkeys & KEY_BUTTUP)
      smenu.browser.selector = MAX(0, smenu.browser.selector - 1);
    if (newkeys & KEY_BUTTDOWN)
      smenu.browser.selector = MIN(smenu.browser.dispentries - 1, smenu.browser.selector + 1);
    if (newkeys & KEY_BUTTLEFT) {
      smenu.browser.selector = MAX(0, smenu.browser.selector - BROWSER_ROWS);
      smenu.browser.seloff   = MAX(0, smenu.browser.seloff - BROWSER_ROWS);
    }
    if (newkeys & KEY_BUTTRIGHT) {
      smenu.browser.selector = MIN(smenu.browser.dispentries - 1, smenu.browser.selector + BROWSER_ROWS);
      smenu.browser.seloff   = MIN(smenu.browser.dispentries - 1, smenu.browser.seloff   + BROWSER_ROWS);
    }
    // Move into a new dir and/or open a file
    if (newkeys & KEY_BUTTA) {
      t_centry *e = sdr_state->filefilter[smenu.browser.selector];
      if (e->isdir) {
        strcat(smenu.browser.cpath, e->fname);
        strcat(smenu.browser.cpath, "/");
        // Push selector history and reset it in the new dir
        memmove(&smenu.browser.selhist[1], &smenu.browser.selhist[0],
                sizeof(smenu.browser.selhist) - sizeof(smenu.browser.selhist[0]));
        smenu.browser.selhist[0] = smenu.browser.selector;
        smenu.browser.selector = 0;
        browser_reload();
      } else {
        char path[MAX_FN_LEN];
        strcpy(path, smenu.browser.cpath);
        strcat(path, e->fname);
        browser_open(path, e->filesize);
      }
    }
    else if (newkeys & KEY_BUTTSEL) {
      // Shows a file management menu.
      spop.pop_num = POPUP_FILE_MGR;
      spop.anim = 0;
      spop.selector = 0;
    }
  }
  if (newkeys & KEY_BUTTB) {
    // Try to go up in the dir structure
    if (movedir_up()) {
      smenu.browser.selector = smenu.browser.selhist[0];
      memmove(&smenu.browser.selhist[0], &smenu.browser.selhist[1],
              sizeof(smenu.browser.selhist) - sizeof(smenu.browser.selhist[0]));
      browser_reload();
    }
  }

  // Selector was updated, figure out how we update the menu params so it
  // can be rendered properly.
  if (smenu.browser.selector < smenu.browser.seloff)
    smenu.browser.seloff = smenu.browser.selector;
  else if (smenu.browser.selector >= smenu.browser.seloff + BROWSER_ROWS)
    smenu.browser.seloff = smenu.browser.selector - BROWSER_ROWS + 1;
}

#ifdef SUPPORT_NORGAMES
static void keypress_menu_norbrowse(unsigned newkeys) {
  if (smenu.fbrowser.maxentries) {
    if (newkeys & KEY_BUTTUP)
      smenu.fbrowser.selector = MAX(0, smenu.fbrowser.selector - 1);
    if (newkeys & KEY_BUTTDOWN)
      smenu.fbrowser.selector = MIN(smenu.fbrowser.maxentries - 1, smenu.fbrowser.selector + 1);
    if (newkeys & KEY_BUTTLEFT) {
      smenu.fbrowser.selector = MAX(0, smenu.fbrowser.selector - NORGAMES_ROWS);
      smenu.fbrowser.seloff   = MAX(0, smenu.fbrowser.seloff - NORGAMES_ROWS);
    }
    if (newkeys & KEY_BUTTRIGHT) {
      smenu.fbrowser.selector = MIN(smenu.fbrowser.maxentries - 1, smenu.fbrowser.selector + NORGAMES_ROWS);
      smenu.fbrowser.seloff   = MIN(smenu.fbrowser.maxentries - 1, smenu.fbrowser.seloff   + NORGAMES_ROWS);
    }

    if (newkeys & KEY_BUTTA)
      browser_open_nor(&sdr_state->nordata.games[smenu.fbrowser.selector]);
    else if (newkeys & KEY_BUTTSEL) {
      // Prompt NOR entry deletion.
      void remove_nor_action(bool confirm) {
        if (!confirm)
          return;

        // Remove game entry, just memmove the other games on top.
        sdr_state->nordata.gamecnt--;
        memmove32(&sdr_state->nordata.games[smenu.fbrowser.selector],
                  &sdr_state->nordata.games[smenu.fbrowser.selector + 1],
                  (sdr_state->nordata.gamecnt - smenu.fbrowser.selector) * sizeof(t_flash_game_entry));

        // Go ahead and write a new metadata entry;
        if (!flashmgr_store(ROM_FLASHMETA_ADDR, FLASH_METADATA_SIZE, (t_reg_entry*)&sdr_state->nordata))
          spop.alert_msg = msgs[lang_id][MSG_ERR_NORUPD];
        flashbrowser_reload();   // Force list reload, free block calculation, etc.
      }
      spop.qpop.message = msgs[lang_id][MSG_Q5_DELNORG];
      spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
      spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
      spop.qpop.option = 0;
      spop.qpop.callback = remove_nor_action;
      spop.qpop.clear_popup_ok = true;
    }

    if (smenu.fbrowser.selector < smenu.fbrowser.seloff)
      smenu.fbrowser.seloff = smenu.fbrowser.selector;
    else if (smenu.fbrowser.selector >= smenu.fbrowser.seloff + NORGAMES_ROWS)
      smenu.fbrowser.seloff = smenu.fbrowser.selector - NORGAMES_ROWS + 1;
  }
}
#endif

static void keypress_menu_settings(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    smenu.set.selector = MAX(0, smenu.set.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    smenu.set.selector = MIN(SettMAX - 1, smenu.set.selector + 1);
  if (newkeys & KEY_BUTTLEFT) {
    if (smenu.set.selector == SettHotkey)
      hotkey_combo = (hotkey_combo + hotkey_listcnt - 1) % hotkey_listcnt;
    else if (smenu.set.selector == SettSaveLoc)
      save_path_default = (save_path_default + SaveDirCNT - 1) % SaveDirCNT;
    #ifdef SUPPORT_NORGAMES
    else if (smenu.set.selector == SettSaveLocNOR)
      save_path_nor_default = (save_path_nor_default + SaveDirNORCNT - 1) % SaveDirNORCNT;
    #endif
    else if (smenu.set.selector == SettStateLoc)
      state_path_default = (state_path_default + StateDirCNT - 1) % StateDirCNT;
    else if (smenu.set.selector == SettSaveBkp)
      backup_sram_default = backup_sram_default ? backup_sram_default - 1 : 0;
    else if (smenu.set.selector == DefsPatchEng)
      patcher_default = (patcher_default + PatchTotalCNT - 1) % PatchTotalCNT;
    else if (smenu.set.selector == DefsRTCSpeed)
      rtcspeed_default = (rtcspeed_default + RTC_SPEED_CNT - 1) % RTC_SPEED_CNT;
  }
  if (newkeys & KEY_BUTTRIGHT) {
    if (smenu.set.selector == SettHotkey)
      hotkey_combo = (hotkey_combo + 1) % hotkey_listcnt;
    else if (smenu.set.selector == SettSaveLoc)
      save_path_default = (save_path_default + 1) % SaveDirCNT;
    #ifdef SUPPORT_NORGAMES
    else if (smenu.set.selector == SettSaveLocNOR)
      save_path_nor_default = (save_path_nor_default + 1) % SaveDirNORCNT;
    #endif
    else if (smenu.set.selector == SettStateLoc)
      state_path_default = (state_path_default + 1) % StateDirCNT;
    else if (smenu.set.selector == SettSaveBkp)
      backup_sram_default = MIN(MAX_BACKUP_CNT, backup_sram_default + 1);
    else if (smenu.set.selector == DefsPatchEng)
      patcher_default = (patcher_default + 1) % PatchTotalCNT;
    else if (smenu.set.selector == DefsRTCSpeed)
      rtcspeed_default = (rtcspeed_default + 1) % RTC_SPEED_CNT;
  }
  if (newkeys & (KEY_BUTTLEFT | KEY_BUTTRIGHT)) {
    if (smenu.set.selector == SettBootType)
      boot_bios_splash ^= 1;
    else if (smenu.set.selector == SettCheatEn)
      enable_cheats ^= 1;
    else if (smenu.set.selector == DefsGamMenu)
      ingamemenu_default ^= 1;
    else if (smenu.set.selector == DefsRTCEnb)
      rtcpatch_default ^= 1;
    else if (smenu.set.selector == DefsLoadPol)
      autoload_default ^= 1;
    else if (smenu.set.selector == DefsSavePol)
      autosave_default ^= 1;
    else if (smenu.set.selector == DefsPrefDS)
      autosave_prefer_ds ^= 1;
    else if (smenu.set.selector == SettFastSD)
      use_slowld ^= 1;
    else if (smenu.set.selector == SettFastEWRAM)
      use_fastew = fastew ? (use_fastew ^ 1) : 0;
    #ifdef SUPPORT_NORGAMES
    else if (smenu.set.selector == SettVerifyNOR)
      use_verify_nor ^= 1;
    else if (smenu.set.selector == SettSlowNOR)
      use_slow_nor ^= 1;
    #endif
  }

  if (newkeys & KEY_BUTTA && smenu.set.selector == DefsRTCVal) {
    void accept_rtc() {
      rtcvalue_default = date2timestamp(&spop.rtcpop.val);
    }
    timestamp2date(rtcvalue_default, &spop.rtcpop.val);
    spop.rtcpop.callback = accept_rtc;
  }
  if (newkeys & KEY_BUTTA && smenu.set.selector == SettSave) {
    smenu.set.selector = 0;
    if (save_settings())
      spop.alert_msg = msgs[lang_id][MSG_OK_SETSAVE];
    else
      spop.alert_msg = msgs[lang_id][MSG_ERR_SETSAVE];
  }
}

static void keypress_menu_uisettings(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    smenu.uiset.selector = MAX(0, smenu.uiset.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    smenu.uiset.selector = MIN(UiSetMAX, smenu.uiset.selector + 1);
  if (newkeys & KEY_BUTTLEFT) {
    if (smenu.uiset.selector == UiSetTheme)
      menu_theme = menu_theme ? menu_theme - 1 : 0;
    else if (smenu.uiset.selector == UiSetASpd)
      anim_speed = anim_speed ? anim_speed - 1 : 0;
    else if (smenu.uiset.selector == UiSetHid)
      hide_hidden ^= 1;
    else if (smenu.uiset.selector == UiSetRect)
      recent_menu ^= 1;
    else if (smenu.uiset.selector == UiSetLang)
      lang_id = (lang_id + LANG_COUNT - 1) % LANG_COUNT;
  }
  if (newkeys & KEY_BUTTRIGHT) {
    if (smenu.uiset.selector == UiSetTheme)
      menu_theme = MIN(THEME_COUNT - 1, menu_theme + 1);
    else if (smenu.uiset.selector == UiSetASpd)
      anim_speed = MIN(animspd_cnt - 1, anim_speed + 1);
    else if (smenu.uiset.selector == UiSetHid)
      hide_hidden ^= 1;
    else if (smenu.uiset.selector == UiSetRect)
      recent_menu ^= 1;
    else if (smenu.uiset.selector == UiSetLang)
      lang_id = (lang_id + 1) % LANG_COUNT;
  }

  if (newkeys & KEY_BUTTA && smenu.uiset.selector == UiSetSave) {
    smenu.uiset.selector = 0;
    if (save_ui_settings())
      spop.alert_msg = msgs[lang_id][MSG_OK_SETSAVE];
    else
      spop.alert_msg = msgs[lang_id][MSG_ERR_SETSAVE];
  }

  // Apply settings immediately
  reload_theme(menu_theme);

  // This is relatively cheap, we can trigger it here already (no sorting)
  if ((newkeys & (KEY_BUTTLEFT | KEY_BUTTRIGHT)) && smenu.uiset.selector == UiSetHid)
    browser_reload_filter();
}

static void keypress_menu_tools(unsigned newkeys) {
  if (newkeys & KEY_BUTTUP)
    smenu.tools.selector = MAX(0, smenu.tools.selector - 1);
  if (newkeys & KEY_BUTTDOWN)
    smenu.tools.selector = MIN(ToolsMAX - 1, smenu.tools.selector + 1);

  if (newkeys & KEY_BUTTA) {
    if (smenu.tools.selector == ToolsSDRAMTest) {
      // Performs a test on the SRAM/SDRAM, ensure they are fine.
      set_supercard_mode(MAPPED_SDRAM, true, false);

      if (sdram_test(loadrom_progress_abort))
        spop.alert_msg = msgs[lang_id][MSG_BAD_SDRAM];
      else
        spop.alert_msg = msgs[lang_id][MSG_GOOD_RAM];

      set_supercard_mode(MAPPED_SDRAM, true, true);
    }
    if (smenu.tools.selector == ToolsSRAMTest) {
      if (sram_test())
        spop.alert_msg = msgs[lang_id][MSG_BAD_SRAM];
      else
        spop.alert_msg = msgs[lang_id][MSG_GOOD_RAM];
    }
    else if (smenu.tools.selector == ToolsBatteryTest) {
      // Go ahead and fill in SRAM with a pattern.
      spop.qpop.message = msgs[lang_id][MSG_Q2_SRAMTST];
      spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
      spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
      spop.qpop.option = 0;
      spop.qpop.callback = sram_battery_test_callback;
      spop.qpop.clear_popup_ok = true;
    }
    else if (smenu.tools.selector == ToolsSDBench) {
      slowsd = use_slowld;
      int ret = sdbench_read(loadrom_progress_abort);
      slowsd = true;
      if (ret < 0)
        spop.alert_msg = msgs[lang_id][MSG_ERR_GENERIC];
      else {
        unsigned speed = 8*1024*1024 / (unsigned)ret;
        npf_snprintf(smenu.info.tstr, sizeof(smenu.info.tstr), msgs[lang_id][MSG_BENCHSPD], speed);
        spop.alert_msg = smenu.info.tstr;
      }
    }
    else if (smenu.tools.selector == ToolsFlashBak) {
      // Backup the flash contents to a file.
      if (dump_flashmem_backup())
        spop.alert_msg = msgs[lang_id][MSG_FLASH_READOK];
      else
        spop.alert_msg = msgs[lang_id][MSG_ERR_GENERIC];

      browser_reload();
    }
    #ifdef SUPPORT_NORGAMES
    else if (smenu.tools.selector == ToolsFlashClr) {
      void flash_clear_callback(bool confirm) {
        if (confirm) {
          // Delete all metadata (data is not really wiped, takes too long)
          if (flashmgr_wipe(ROM_FLASHMETA_ADDR, FLASH_METADATA_SIZE))
            spop.alert_msg = msgs[lang_id][MSG_NOR_CLOK];
          else
            spop.alert_msg = msgs[lang_id][MSG_ERR_NORUPD];

          flashbrowser_reload();     // Ensure we clear the NOR entries from RAM.
        }
      }
      // Prompt the user for clearing the memory.
      spop.qpop.message = msgs[lang_id][MSG_Q6_CLRNOR];
      spop.qpop.default_button = msgs[lang_id][MSG_Q_NO];
      spop.qpop.confirm_button = msgs[lang_id][MSG_Q_YES];
      spop.qpop.option = 0;
      spop.qpop.callback = flash_clear_callback;
      spop.qpop.clear_popup_ok = true;
    }
    #endif
  }
}

static void keypress_menu_info(unsigned newkeys) {
  if (newkeys & KEY_BUTTA)
    smenu.info.selector = (smenu.info.selector + 1) % 4;
  if ((curr_pressed_keys() & FLASH_UNLOCK_KEYS) == FLASH_UNLOCK_KEYS)
    enable_flashing = true;
}

#ifdef SUPERCHIS_IO
static int xmb_choice_move(unsigned keys, int current, int low, int high) {
  int move = !!(keys & KEY_BUTTDOWN) - !!(keys & KEY_BUTTUP);
  move += XmbPanelRows * (!!(keys & KEY_BUTTR) - !!(keys & KEY_BUTTL));
  return MAX(low, MIN(high,current+move));
}

static int xmb_adjust_direction(unsigned keys) {
  return !!(keys & KEY_BUTTRIGHT) - !!(keys & KEY_BUTTLEFT);
}

static void xmb_apply_system_choice(bool ui, int row, int choice) {
  const t_xmb_system_option *opt = &xmb_system_options(ui)[row];
  if (!opt->value) {
    patcher_default = choice;
    return;
  }
  unsigned value = choice ^ opt->invert;
  if (*opt->value == value) return;
  *opt->value = value;
  if (ui && row == UiSetTheme)
    reload_theme(menu_theme);
  else if (ui && row == UiSetHid)
    browser_reload_filter();
}

static void keypress_xmb_system(unsigned keys) {
  bool ui = smenu.menu_tab == MENUTAB_UILANG;
  int *cursor = xmb_system_selector(ui);
  int row = *cursor;
  if (xmb_system_value_open) {
    if (keys & (KEY_BUTTB | KEY_BUTTLEFT)) {
      xmb_system_value_open = false;
      return;
    }
    int count = xmb_system_count(ui,row);
    xmb_system_value = xmb_choice_move(keys,xmb_system_value,0,count-1);
    if (keys & KEY_BUTTA) {
      xmb_apply_system_choice(ui,row,xmb_system_value);
      xmb_system_value_open = false;
    }
    return;
  }
  if (xmb_system_defaults && (keys & KEY_BUTTB)) {
    xmb_system_defaults = false;
    *cursor = SettTitle2;
    return;
  }
  int low = ui ? 0 : xmb_system_defaults ? DefsPatchEng : SettHotkey;
  int high = ui ? UiSetSave : xmb_system_defaults ? DefsPrefDS : SettTitle2+1;
  if (!ui && row==SettSave)
    row = high;
  row = xmb_choice_move(keys, MAX(low,row), low, high);
  if (!ui && !xmb_system_defaults && row==high)
    row = SettSave;
  if (*cursor != row)
    smenu.anim_state = 0;
  *cursor = row;
  int count = xmb_system_count(ui,row);
  int dir = xmb_adjust_direction(keys);
  if (dir && count) {
    int current = xmb_current_system_choice(ui,row);
    xmb_apply_system_choice(ui,row,(current + dir + count) % count);
    return;
  }
  if (!(keys & (KEY_BUTTA | KEY_BUTTRIGHT)))
    return;
  if (!ui && row==SettTitle2) {
    xmb_system_defaults = true;
    *cursor = DefsPatchEng;
  } else if (ui && row==UiSetSave) {
    if (keys & KEY_BUTTA)
      keypress_menu_uisettings(KEY_BUTTA);
  } else if (!ui && row==SettSave) {
    if (keys & KEY_BUTTA) {
      keypress_menu_settings(KEY_BUTTA);
      *cursor = SettHotkey;
    }
  } else if (!ui && row==DefsRTCVal) {
    keypress_menu_settings(KEY_BUTTA);
    xmb_system_value_open = spop.rtcpop.callback != NULL;
  } else {
    xmb_system_value = xmb_current_system_choice(ui,row);
    xmb_system_value_open = true;
  }
}

static void keypress_xmb_clock(unsigned keys) {
  unsigned field = spop.rtcpop.selector;
  if (xmb_clock_value_open) {
    if (keys & (KEY_BUTTB | KEY_BUTTLEFT)) {
      xmb_clock_value_open = false;
      return;
    }
    xmb_clock_value = xmb_choice_move(keys,xmb_clock_value,xmb_clock_bound(false),xmb_clock_bound(true));
    if (keys & KEY_BUTTA) {
      ((int8_t*)&spop.rtcpop.val)[field] = xmb_clock_value;
      fixdate(&spop.rtcpop.val);
      xmb_clock_value_open = false;
    }
    return;
  }
  bool cancel = keys & KEY_BUTTB;
  if (cancel || (field==5 && (keys & KEY_BUTTA))) {
    if (!cancel)
      spop.rtcpop.callback();
    spop.rtcpop.callback = NULL;
    spop.rtcpop.selector = 0;
    xmb_game_value_open = xmb_system_value_open = false;
  } else if (field < 5 && xmb_adjust_direction(keys)) {
    int8_t *parts = (int8_t*)&spop.rtcpop.val;
    int value = parts[field] + xmb_adjust_direction(keys);
    parts[field] = MAX(xmb_clock_bound(false), MIN(xmb_clock_bound(true),value));
    fixdate(&spop.rtcpop.val);
  } else if ((keys & KEY_BUTTA) && field<5) {
    xmb_clock_value = ((const int8_t*)&spop.rtcpop.val)[field];
    xmb_clock_value_open = true;
  } else {
    spop.rtcpop.selector = xmb_choice_move(keys,field,0,5);
  }
}

static unsigned xmb_move_game_value(unsigned mask, int current, int dir, bool wrap) {
  int start = current;
  for (int i = 0; i < PatchOptCNT; ++i) {
    current += dir;
    if (current < 0 || current >= PatchOptCNT) {
      if (!wrap) return start;
      current = dir > 0 ? 0 : PatchOptCNT-1;
    }
    if (mask & (1u << current)) return current;
  }
  return start;
}

static void xmb_open_game_page(unsigned action) {
  bool write = spop.pop_num == POPUP_GBA_NORWRITE;
  xmb_game_action = action;
  spop.anim = 0;
  spop.selector = 0;
  if (action == XmbGameShowDetails) {
    xmb_game_page = XmbGameDetails;
    spop.submenu = GbaLoadPopInfo;
  } else if (action == XmbGameShowPatching || write) {
    xmb_game_page = XmbGamePatching;
    spop.submenu = write ? GbaNorWrPatch : GbaLoadPopPatch;
  } else {
    xmb_game_page = XmbGameLoading;
    spop.submenu = spop.pop_num == POPUP_GBA_LOAD ? GbaLoadPopLoadS : GbaNorLoad;
  }
}

static void keypress_xmb_game(unsigned keys) {
  bool tf = spop.pop_num == POPUP_GBA_LOAD;
  bool write = spop.pop_num == POPUP_GBA_NORWRITE;
  bool apply_value = false, enter_clock = false;
  if (xmb_game_page == XmbGameActions) {
    unsigned count = tf ? 4 : 3;
    if (keys & (KEY_BUTTB | KEY_BUTTLEFT)) {
      spop.pop_num = POPUP_NONE;
      return;
    }
    if ((keys & KEY_BUTTUP) && xmb_game_action > 0)
      xmb_game_action--;
    else if ((keys & KEY_BUTTDOWN) && xmb_game_action + 1 < count)
      xmb_game_action++;
    if (xmb_game_action == XmbGameStart) {
      if (!(keys & KEY_BUTTA)) return;
      keys = KEY_BUTTA;
    } else {
      if (!(keys & (KEY_BUTTA | KEY_BUTTRIGHT))) return;
      xmb_open_game_page(xmb_game_action);
      return;
    }
  } else if (xmb_game_value_open) {
    if (keys & (KEY_BUTTB | KEY_BUTTLEFT)) {
      xmb_game_value_open = false;
      spop.anim = 0;
      return;
    }
    t_xmb_setting setting = xmb_game_setting();
    if (keys & (KEY_BUTTUP | KEY_BUTTDOWN)) {
      int dir = keys & KEY_BUTTUP ? -1 : 1;
      xmb_game_value = xmb_move_game_value(setting.mask,xmb_game_value,dir,false);
    }
    if (!(keys & KEY_BUTTA)) return;
    apply_value = true;
    keys = setting.current != xmb_game_value ? KEY_BUTTRIGHT : 0;
  } else {
    if ((keys & KEY_BUTTB) || (xmb_game_page == XmbGameDetails && (keys & KEY_BUTTLEFT))) {
      xmb_game_page = XmbGameActions;
      spop.submenu = GbaLoadPopInfo;
      spop.selector = 0;
      spop.anim = 0;
      return;
    }
    // L/R 只在详情和设置页之间切换，启动和写入仍在游戏操作页执行。
    if (keys & (KEY_BUTTL | KEY_BUTTR)) {
      int pages = tf ? 3 : 2;
      int step = keys & KEY_BUTTR ? 1 : pages-1;
      xmb_open_game_page(XmbGameShowDetails + (xmb_game_action-XmbGameShowDetails+step) % pages);
      return;
    }
    if (xmb_game_page == XmbGameDetails) return;
    int dir = xmb_adjust_direction(keys);
    if ((keys & KEY_BUTTA) || dir) {
      t_xmb_setting setting = xmb_game_setting();
      if (!setting.mask) {
        if (!(keys & KEY_BUTTA)) return;
        enter_clock = xmb_game_page == XmbGameLoading && spop.selector == GBALdSetRTC;
        keys = KEY_BUTTA;
      } else if (dir) {
        xmb_game_value = xmb_move_game_value(setting.mask,setting.current,dir,true);
        if (xmb_game_value == setting.current) return;
        // 与列表确认共用原有设置处理，保留补丁和存档选项之间的联动。
        xmb_game_value_open = true;
        apply_value = true;
        keys = KEY_BUTTRIGHT;
      } else {
        xmb_game_value = setting.current;
        xmb_game_value_open = true;
        spop.anim = 0;
        return;
      }
    } else if (keys & (KEY_BUTTUP | KEY_BUTTDOWN))
      spop.anim = 0;
  }

  bool launching = !write && xmb_game_page==XmbGameActions;
  if (launching) orbit_ignite();
  if (tf)
    keypress_popup_loadgba(keys);
  else if (write)
    keypress_popup_norwrite(keys);
  else
    keypress_popup_norload(keys);
  if (launching) orbit_cancel();

  if (enter_clock)
    xmb_game_value_open = spop.rtcpop.callback != NULL;
  if (apply_value) {
    xmb_game_value_open = false;
    spop.anim = 0;
  }
}
#endif

#ifdef SUPERCHIS_IO
static void menu_handle_keypress(unsigned newkeys) {
#else
void menu_keypress(unsigned newkeys) {
#endif
  if (spop.alert_msg) {
    // Modal message pop up!
    if (newkeys & (KEY_BUTTA | KEY_BUTTB))
      spop.alert_msg = NULL;
  }
  else if (spop.qpop.message) {
    // Modal confirm/question dialog
    if (newkeys & (KEY_BUTTUP | KEY_BUTTDOWN))
      spop.qpop.option ^= 1;
    else if (newkeys & KEY_BUTTB)
      spop.qpop.message = NULL;   // Exit the modal dialog.
    else if (newkeys & KEY_BUTTA) {
      if (spop.qpop.callback) {
        if (spop.qpop.option && spop.qpop.clear_popup_ok)
          spop.pop_num = POPUP_NONE;
        spop.qpop.callback(spop.qpop.option);
      }
      spop.qpop.message = NULL;   // Exit the modal dialog.
    }
  }
  else if (spop.rtcpop.callback) {
    #ifdef SUPERCHIS_IO
    keypress_xmb_clock(newkeys);
    #else
    if (newkeys & KEY_BUTTLEFT)
      spop.rtcpop.selector = MAX(0, spop.rtcpop.selector - 1);
    if (newkeys & KEY_BUTTRIGHT)
      spop.rtcpop.selector = MIN(4, spop.rtcpop.selector + 1);

    if (newkeys & KEY_BUTTUP)
      ((uint8_t*)&spop.rtcpop.val)[spop.rtcpop.selector]++;
    if (newkeys & KEY_BUTTDOWN)
      ((uint8_t*)&spop.rtcpop.val)[spop.rtcpop.selector]--;

    if (newkeys & (KEY_BUTTUP|KEY_BUTTDOWN))
      fixdate(&spop.rtcpop.val);

    if (newkeys & KEY_BUTTB) {
      spop.rtcpop.selector = 0;
      spop.rtcpop.callback = NULL;
    }
    else if (newkeys & KEY_BUTTA) {
      spop.rtcpop.selector = 0;
      spop.rtcpop.callback();
      spop.rtcpop.callback = NULL;
    }
    #endif
  }
  #ifdef SUPERCHIS_IO
  else if (xmb_game_popup())
    keypress_xmb_game(newkeys);
  #endif
  else if (spop.pop_num) {
    const int subcnt = popup_windows[spop.pop_num - 1].max_submenu;
    if (newkeys & KEY_BUTTL)
      spop.submenu = (spop.submenu + subcnt - 1) % subcnt;
    if (newkeys & KEY_BUTTR)
      spop.submenu = (spop.submenu + 1) % subcnt;

    // Close pop-up on B button
    if (newkeys & KEY_BUTTB)
      spop.pop_num = 0;
    else {
      const t_mkeyupd_fn keyfns[] = {
        NULL,
        keypress_popup_loadgba,
        keypress_popup_savefile,
        keypress_popup_flash,
        keypress_popup_filemgr,
        #ifdef SUPPORT_NORGAMES
        keypress_popup_norwrite,
        keypress_popup_norload,
        #endif
      };
      keyfns[spop.pop_num](newkeys);
    }
  } else {
    // Menu change via trigger buttons
    #ifdef SUPERCHIS_IO
    int mintab = orbit_first_tab();
    if (xmb_system_defaults || xmb_system_value_open) {
      keypress_xmb_system(newkeys);
      return;
    }
    bool top = smenu.menu_tab <= MENUTAB_NORBROWSE || smenu.menu_tab == MENUTAB_SYS;
    int dir = !!(newkeys & KEY_BUTTR) - !!(newkeys & KEY_BUTTL);
    if (newkeys == KEY_BUTTSTA && smenu.menu_tab <= MENUTAB_NORBROWSE) {
      orbit_via_sys = false;
      smenu.menu_tab = MENUTAB_SETTINGS;
      return;
    }
    if (newkeys == KEY_BUTTB && smenu.menu_tab >= MENUTAB_SETTINGS) {
      if (orbit_via_sys && smenu.menu_tab != MENUTAB_SYS) {
        orbit_category = smenu.menu_tab;
        smenu.menu_tab = MENUTAB_SYS;
      } else {
        smenu.menu_tab = MAX(orbit_source,mintab);
      }
      return;
    }
    if (dir && top) {
      int face = orbit_face(smenu.menu_tab);
      int next = mintab + orbit_wrap(face-mintab+dir,MENUTAB_SETTINGS+1-mintab);
      smenu.menu_tab = next == MENUTAB_SETTINGS ? MENUTAB_SYS : next;
      smenu.anim_state = 0;
      return;
    }
    if (smenu.menu_tab == MENUTAB_SYS) {
      orbit_category = xmb_choice_move(newkeys,orbit_category,MENUTAB_SETTINGS,MENUTAB_INFO);
      if (newkeys & KEY_BUTTA) {
        orbit_via_sys = true;
        smenu.menu_tab = orbit_category;
      }
      return;
    }
    if (dir) {
      int next = smenu.menu_tab+dir;
      if (orbit_via_sys) {
        if (next < MENUTAB_SETTINGS) next = MENUTAB_INFO;
        if (next > MENUTAB_INFO) next = MENUTAB_SETTINGS;
      } else if (next < mintab || next >= MENUTAB_MAX) return;
      smenu.menu_tab = next;
      smenu.anim_state = 0;
      return;
    }
    if (smenu.menu_tab==MENUTAB_INFO && (newkeys & (KEY_BUTTLEFT|KEY_BUTTRIGHT))) {
      int page = smenu.info.selector + (newkeys & KEY_BUTTLEFT ? -1 : 1);
      smenu.info.selector = MAX(0, MIN(3, page));
      return;
    }
    if (smenu.menu_tab==MENUTAB_SETTINGS || smenu.menu_tab==MENUTAB_UILANG) {
      keypress_xmb_system(newkeys);
      return;
    }
    #else
    int mintab = (recent_menu && smenu.recent.maxentries) ? MENUTAB_RECENT : MENUTAB_ROMBROWSE;
    if (newkeys & KEY_BUTTL)
      smenu.menu_tab = MAX((int)smenu.menu_tab - 1, mintab);
    else if (newkeys & KEY_BUTTR)
      smenu.menu_tab = MIN(smenu.menu_tab + 1, MENUTAB_MAX - 1);

    #endif
    if (newkeys & (KEY_BUTTL | KEY_BUTTR | KEY_BUTTLEFT | KEY_BUTTRIGHT | KEY_BUTTUP | KEY_BUTTDOWN))
      smenu.anim_state = 0;

    const t_mkeyupd_fn keyfns[] = {
      keypress_menu_recent,
      keypress_menu_browse,
      #ifdef SUPPORT_NORGAMES
      keypress_menu_norbrowse,
      #endif
      keypress_menu_settings,
      keypress_menu_uisettings,
      keypress_menu_tools,
      keypress_menu_info,
    };
    keyfns[smenu.menu_tab](newkeys);
  }
}

#ifdef SUPERCHIS_IO
static unsigned xmb_sound_view(void) {
  return ((unsigned)smenu.menu_tab << 8) | (spop.pop_num << 4) | xmb_active_depth() |
         (!!spop.alert_msg << 12) | (!!spop.qpop.message << 13) | (!!spop.rtcpop.callback << 14) |
         (xmb_game_page << 16);
}

static unsigned xmb_sound_focus(void) {
  if (spop.alert_msg)
    return 0;
  if (spop.qpop.message)
    return spop.qpop.option;
  if (spop.rtcpop.callback) {
    if (xmb_clock_value_open) return xmb_clock_value;
    unsigned field = spop.rtcpop.selector;
    const uint8_t *parts = (const uint8_t*)&spop.rtcpop.val;
    return field == 5 ? field : field | (parts[field] << 8);
  }
  if (xmb_game_popup()) {
    if (xmb_game_value_open)
      return xmb_game_value;
    if (xmb_game_page == XmbGameActions) return xmb_game_action;
    if (xmb_game_page == XmbGameDetails) return 0;
    return spop.selector | (xmb_game_setting().current << 8);
  }
  if (spop.pop_num)
    return ((unsigned)spop.submenu << 8) | (unsigned)spop.selector;
  if (xmb_system_value_open)
    return xmb_system_value;
  switch (smenu.menu_tab) {
    case MENUTAB_SYS: return orbit_category;
    case MENUTAB_RECENT: return smenu.recent.selector;
    case MENUTAB_ROMBROWSE:
      return (strlen(smenu.browser.cpath) << 16) | (uint16_t)smenu.browser.selector;
    case MENUTAB_NORBROWSE: return smenu.fbrowser.selector;
    case MENUTAB_SETTINGS:
    case MENUTAB_UILANG: {
      bool ui = smenu.menu_tab == MENUTAB_UILANG;
      int row = *xmb_system_selector(ui);
      return row | (xmb_current_system_choice(ui,row) << 8);
    }
    case MENUTAB_TOOLS: return smenu.tools.selector;
    case MENUTAB_INFO: return smenu.info.selector | (enable_flashing<<8);
  }
  return 0;
}

// 确认候选、关闭提示和提交写入都会关闭窗口，按操作含义区分声音。
static enum orbit_sound orbit_key_sound(unsigned keys, bool picking) {
  if (spop.alert_msg || (keys & KEY_BUTTB)) return OrbitBack;
  if (keys & KEY_BUTTA) {
    if (spop.qpop.message) return spop.qpop.option ? OrbitCommit : OrbitBack;
    if (spop.pop_num==POPUP_SAVFILE) return spop.selector==SavQuit ? OrbitBack : OrbitCommit;
    if (spop.rtcpop.callback && spop.rtcpop.selector==5) return OrbitCommit;
    if (picking) return OrbitSelect;
    if (smenu.menu_tab==MENUTAB_INFO) return OrbitTurn;
    return OrbitEnter;
  }
  if (keys & (KEY_BUTTL|KEY_BUTTR)) return OrbitTurn;
  if (keys & (KEY_BUTTSTA|KEY_BUTTSEL)) return OrbitEnter;
  if (keys & (KEY_BUTTLEFT|KEY_BUTTRIGHT))
    return xmb_show_options() ? OrbitAdjust : OrbitTurn;
  return OrbitTick;
}

static bool orbit_write_result(void) {
  static const unsigned messages[] = {
    MSG_OK_SETSAVE, MSG_REMEMB_CFG_OK, MSG_NOR_WROK, MSG_NOR_CLOK,
    MSG_OK_DELFILE, MSG_FLASH_READOK, MSG_FWUPD_DONE
  };
  for (unsigned i=0; i<sizeof(messages)/sizeof(messages[0]); ++i)
    if (spop.alert_msg==msgs[lang_id][messages[i]]) return true;
  return false;
}

void menu_keypress(unsigned newkeys) {
  unsigned view = xmb_sound_view(), focus = xmb_sound_focus();
  t_xmb_view previous = xmb_current_view();
  bool picking = xmb_picker_open();
  enum orbit_sound sound = orbit_key_sound(newkeys,picking);
  bool home = orbit_library() && !spop.pop_num;
  menu_handle_keypress(newkeys);
  orbit_rotate(newkeys);
  bool changed_view = view != xmb_sound_view();
  if (home && orbit_library() && !spop.pop_num && smenu.menu_tab == previous.tab &&
      ((newkeys & (KEY_BUTTLEFT | KEY_BUTTRIGHT)) ||
       (smenu.menu_tab == MENUTAB_ROMBROWSE && (focus>>16) != strlen(smenu.browser.cpath))))
    orbit_rows[smenu.menu_tab] = MIN(5,MAX(0,*orbit_selector()));
  unsigned next_focus = xmb_sound_focus();
  bool changed_focus = focus != next_focus;
  if (changed_view || changed_focus) xmb_value_motion.anim = 0;
  xmb_value_motion.direction = 0;
  if (xmb_picker_open()) {
    if (!picking || changed_focus) xmb_picker_choices();
  } else if (!changed_view && changed_focus && xmb_show_options() && xmb_adjust_direction(newkeys)) {
    xmb_value_motion.direction = xmb_adjust_direction(newkeys);
    strbcpy(xmb_value_motion.previous,xmb_value_motion.current,sizeof(xmb_value_motion.previous));
  }
  if ((newkeys & (KEY_BUTTL | KEY_BUTTR)) &&
      (xmb_game_popup() || (previous.tab >= MENUTAB_SETTINGS && previous.tab <= MENUTAB_INFO &&
                            smenu.menu_tab >= MENUTAB_SETTINGS && smenu.menu_tab <= MENUTAB_INFO)) &&
      (previous.tab != smenu.menu_tab || previous.page != xmb_game_page)) {
    xmb_picker.phase = 0;
    xmb_start_page(previous,newkeys & KEY_BUTTR ? 1 : -1);
  } else if (changed_view || changed_focus) {
    xmb_page_motion.remaining = 0;
    if (!picking && !xmb_picker_open()) xmb_picker.phase = 0;
  }
  int dir = (newkeys == KEY_BUTTDOWN) - (newkeys == KEY_BUTTUP);
  xmb_scroll_input(changed_view ? 0 : dir);
  if (changed_view || changed_focus) {
    if (home != (orbit_library() && !spop.pop_num)) orbit_title_anim = 0;
    if (spop.alert_msg && orbit_write_result())
      sound = OrbitCommit;
    else if (changed_view && (newkeys & (KEY_BUTTLEFT|KEY_BUTTRIGHT)))
      sound = newkeys & KEY_BUTTLEFT ? OrbitBack : OrbitEnter;
    orbit_play(sound);
  }
}
#endif

// Only repeat keys A/B and Dir
const uint16_t keyrep = 0x0F3;
static uint32_t keyreptmr[10] = {0};
static uint8_t  keyrepcnt[10] = {0};
static uint32_t prev_keys = 0;

// Handle button input. Supports key re-press whenever a button is held for a while.
// This key repeat pattern can be tuned for speed and what not.
uint16_t get_keypress() {
  uint32_t ckeys = curr_pressed_keys();
  uint32_t mkeys = 0;
  #ifdef SUPERCHIS_IO
  orbit_repeating = false;
  #endif
  for (unsigned i = 0; i < 10; i++) {
    if (ckeys & (1 << i)) {
      bool repeat = ((1 << i) & keyrep) != 0;
      #ifdef SUPERCHIS_IO
      bool home = !spop.pop_num && !spop.qpop.message && !spop.rtcpop.callback && !spop.alert_msg;
      bool side = home && !xmb_system_defaults && !xmb_system_value_open && (i==8 || i==9);
      bool list = (i==6 || i==7) && !spop.alert_msg && !spop.qpop.message;
      bool page = home && (i==4 || i==5) &&
                  (smenu.menu_tab<=MENUTAB_NORBROWSE || smenu.menu_tab==MENUTAB_INFO);
      repeat |= side;
      #endif
      if (!(prev_keys & (1 << i))) {
        keyreptmr[i] = systime() + KEY_REPEAT_INITIAL;
        #ifdef SUPERCHIS_IO
        if (side || list || page) keyreptmr[i]=systime()+(list ? 188 : 288);
        #endif
        mkeys |= (1 << i);
        keyrepcnt[i] = 0;
      }
      else if (repeat && systime() > keyreptmr[i]) {
        #ifdef SUPERCHIS_IO
        if (side && (smenu.menu_tab<=MENUTAB_NORBROWSE || smenu.menu_tab==MENUTAB_SYS)) {
          orbit_repeating = true;
          keyreptmr[i] = systime()+132;
        } else if (side || list || page) {
          static const uint8_t intervals[2][4]={{76,60,43,43},{143,110,76,43}};
          keyreptmr[i]=systime()+intervals[side || page][MIN(keyrepcnt[i],3)];
          if (keyrepcnt[i]<3) keyrepcnt[i]++;
        } else
        #endif
        if (keyrepcnt[i] > KEY_REPEAT_CNT1)
          keyreptmr[i] = systime() + KEY_REPEAT_FAST;
        else {
          keyreptmr[i] = systime() + KEY_REPEAT_MID;
          keyrepcnt[i]++;
        }
        mkeys |= (1 << i);
      }
    }
    else
      keyreptmr[i] = 0;
  }

  #ifdef SUPERCHIS_IO
  if (orbit_library() && !spop.pop_num && !spop.alert_msg)
    mkeys = orbit_scroll(ckeys,prev_keys,mkeys);
  #endif
  prev_keys = ckeys;
  return mkeys;
}

