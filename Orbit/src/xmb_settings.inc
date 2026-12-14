typedef struct {
  uint8_t *value;
  uint8_t label, choices;
  uint8_t count, invert;
} t_xmb_system_option;

static const t_xmb_system_option xmb_global_options[SettMAX] = {
  [SettHotkey]    = {&hotkey_combo,        MSG_SETT_HOTK,     0, hotkey_listcnt},
  [SettBootType]  = {&boot_bios_splash,    MSG_SETT_BOOT,     MSG_BOOT_TYPE0, 2},
  [SettFastSD]    = {&use_slowld,          MSG_SETT_FASTSD,   MSG_KNOB_DISABLED, 2, 1},
  [SettVerifyNOR] = {&use_verify_nor,      MSG_SETT_VERNOR,   MSG_KNOB_DISABLED, 2},
  [SettSlowNOR]   = {&use_slow_nor,        MSG_SETT_SLOWNOR,  MSG_KNOB_DISABLED, 2},
  [SettFastEWRAM] = {&use_fastew,          MSG_SETT_FASTEW,   MSG_KNOB_DISABLED, 2},
  [SettSaveLoc]   = {&save_path_default,   MSG_SETT_SAVET,    0, SaveDirCNT},
  [SettSaveLocNOR]= {&save_path_nor_default,MSG_SETT_SAVETX,   0, SaveDirNORCNT},
  [SettSaveBkp]   = {&backup_sram_default, MSG_SETT_SAVEBK,   0, MAX_BACKUP_CNT+1},
  [SettStateLoc]  = {&state_path_default,  MSG_SETT_STATET,   0, StateDirCNT},
  [SettCheatEn]   = {&enable_cheats,      MSG_SETT_CHTEN,    MSG_KNOB_DISABLED, 2},
  [SettTitle2]    = {NULL,                MSG_SET_TITL2,    0, 0},
  [DefsPatchEng]  = {NULL,                MSG_DEFS_PATCH,   0, PatchTotalCNT},
  [DefsGamMenu]   = {&ingamemenu_default,  MSG_LOADER_MENU,  MSG_KNOB_DISABLED, 2},
  [DefsRTCEnb]    = {&rtcpatch_default,    MSG_LOADER_RTCE,  MSG_KNOB_DISABLED, 2},
  [DefsRTCVal]    = {NULL,                MSG_DEF_RTCVAL,   0, 0},
  [DefsRTCSpeed]  = {&rtcspeed_default,   MSG_DEF_SPEED,    0, RTC_SPEED_CNT},
  [DefsLoadPol]   = {&autoload_default,   MSG_LOADER_LOADP, MSG_DEF_LOADP0, 2, 1},
  [DefsSavePol]   = {&autosave_default,   MSG_LOADER_SAVEP, MSG_DEF_SAVEP0, 2, 1},
  [DefsPrefDS]    = {&autosave_prefer_ds,  MSG_LOADER_PREFDS,MSG_KNOB_DISABLED, 2},
  [SettSave]      = {NULL,                MSG_UIS_SAVE,     0, 0},
};

static const t_xmb_system_option xmb_ui_options[] = {
  [UiSetTheme] = {&menu_theme, MSG_UIS_THEME, 0, THEME_COUNT},
  [UiSetLang]  = {&lang_id,     MSG_UIS_LANG,  0, LANG_COUNT},
  [UiSetRect]  = {&recent_menu, MSG_UIS_RECNT, MSG_KNOB_DISABLED, 2},
  [UiSetASpd]  = {&anim_speed,  MSG_UIS_ANSPD, MSG_UIS_SPD0, animspd_cnt},
  [UiSetHid]   = {&hide_hidden, MSG_UIS_BHID,  MSG_KNOB_DISABLED, 2, 1},
  [UiSetSave]  = {NULL,         MSG_UIS_SAVE,  0, 0},
};

static bool xmb_system_defaults, xmb_system_value_open, xmb_clock_value_open;
static int xmb_system_value, xmb_clock_value;

// ARM7 Thumb 返回序列会借用 r1，避免跨调用分配把列表行号留在该寄存器。
static __attribute__((noipa)) bool xmb_show_options(void) {
  if (xmb_game_popup())
    return xmb_game_page == XmbGameLoading || xmb_game_page == XmbGamePatching;
  return smenu.menu_tab == MENUTAB_SETTINGS || smenu.menu_tab == MENUTAB_UILANG;
}

static __attribute__((noipa)) bool xmb_picker_open(void) {
  if (spop.rtcpop.callback) return xmb_clock_value_open;
  return xmb_game_popup() ? xmb_game_value_open : xmb_system_value_open;
}

static int *xmb_system_selector(bool ui) {
  return ui ? &smenu.uiset.selector : &smenu.set.selector;
}

static const t_xmb_system_option *xmb_system_options(bool ui) {
  return ui ? xmb_ui_options : xmb_global_options;
}

static int xmb_system_count(bool ui, int row) {
  return !ui && row == SettFastEWRAM && !fastew ? 1 : xmb_system_options(ui)[row].count;
}

static int xmb_current_system_choice(bool ui, int row) {
  const t_xmb_system_option *opt = &xmb_system_options(ui)[row];
  if (xmb_system_count(ui,row) == 1) return 0;
  return opt->value ? *opt->value ^ opt->invert : patcher_default;
}

static const char *xmb_system_choice(bool ui, int row, int value, char *temp) {
  unsigned choices = xmb_system_options(ui)[row].choices;
  if (choices)
    return msgs[lang_id][choices+value];
  if (ui) {
    if (row == UiSetLang)
      return msgs[value][MSG_LANG_NAME];
    ++value;
  } else switch (row) {
    case SettHotkey: return hotkey_list[value].cname;
    case SettSaveLoc:
    case SettSaveLocNOR: return value == SaveRomName ? msgs[lang_id][MSG_NEXTTO_ROM] : save_paths[value];
    case SettStateLoc: return savestates_paths_display[value];
    case DefsPatchEng: return patch_option_name(value);
    case DefsRTCSpeed: return msgs[lang_id][value ? MSG_RTC_SPD0 + value - 1 : MSG_STILLRTC];
  }
  npf_snprintf(temp, 12, "%d", value);
  return temp;
}

static void xmb_system_rows(volatile uint8_t *frame, bool ui, bool defaults) {
  static const uint8_t global_icons[SettMAX] = {
    [SettHotkey]=ICON_SETTINGS, [SettBootType]=ICON_GBACART, [SettFastSD]=ICON_DISK,
    [SettVerifyNOR]=ICON_FLASH, [SettSlowNOR]=ICON_FLASH, [SettFastEWRAM]=ICON_FLASH, [SettSaveLoc]=ICON_FOLDER,
    [SettSaveLocNOR]=ICON_FOLDER, [SettSaveBkp]=ICON_DISK, [SettStateLoc]=ICON_FOLDER,
    [SettCheatEn]=ICON_TOOLS, [SettTitle2]=ICON_GBACART, [DefsPatchEng]=ICON_TOOLS,
    [DefsGamMenu]=ICON_SETTINGS, [DefsRTCEnb]=ICON_RECENT, [DefsRTCVal]=ICON_RECENT,
    [DefsRTCSpeed]=ICON_RECENT, [DefsLoadPol]=ICON_DISK, [DefsSavePol]=ICON_DISK,
    [DefsPrefDS]=ICON_DISK, [SettSave]=ICON_DISK,
  };
  static const uint8_t ui_icons[] = {
    ICON_UILANG_SETTINGS, ICON_INFO, ICON_RECENT, ICON_SETTINGS, ICON_HFOLDER, ICON_DISK,
  };
  const t_xmb_system_option *options = xmb_system_options(ui);
  int begin = ui ? 0 : defaults ? DefsPatchEng : SettHotkey;
  int end = ui ? UiSetSave : defaults ? DefsPrefDS : SettTitle2+1;
  int focus = *xmb_system_selector(ui);
  if (!ui && !defaults && focus == SettSave)
    focus = end;
  focus = MAX(begin, focus);
  t_xmb_list list = xmb_list_layout(focus,begin,end,false);
  for (int row=list.first; row<=list.last; ++row) {
    int item = !ui && !defaults && row==end ? SettSave : row;
    const char *name = msgs[lang_id][options[item].label];
    int y = xmb_row_y(list,row);
    unsigned icon = ui ? ui_icons[item] : global_icons[item];
    char temp[24];
    const char *value = NULL;
    int count = xmb_system_count(ui,item);
    if (count) {
      int current = xmb_current_system_choice(ui,item);
      value = xmb_system_choice(ui,item,current,temp);
    } else if (!ui && item == DefsRTCVal) {
      t_dec_date date;
      timestamp2date(rtcvalue_default,&date);
      npf_snprintf(temp,sizeof(temp),"20%02d/%02d/%02d %02d:%02d",
                   date.year,date.month,date.day,date.hour,date.min);
      value = temp;
    }
    xmb_option_row(frame,name,value,y,row==focus,count>1,1+icon);
  }
}

static void render_xmb_system(volatile uint8_t *frame) {
  bool ui = smenu.menu_tab == MENUTAB_UILANG;
  xmb_system_rows(frame,ui,xmb_system_defaults);
}

static const uint16_t xmb_clock_labels[] = {
  MSG_XMB_YEAR, MSG_XMB_MONTH, MSG_XMB_DAY, MSG_XMB_HOUR, MSG_XMB_MINUTE, MSG_XMB_GAME_APPLY,
};

static int xmb_clock_bound(bool upper) {
  static const uint8_t lows[] = {0,1,1,0,0};
  static const uint8_t highs[] = {99,12,31,23,59};
  unsigned field = spop.rtcpop.selector;
  if (upper && field==2) {
    t_dec_date date = spop.rtcpop.val;
    date.day = 0;
    fixdate(&date);
    return date.day;
  }
  return upper ? highs[field] : lows[field];
}

static void render_xmb_clock(volatile uint8_t *frame) {
  bool system_clock = !xmb_game_popup();
  int field = spop.rtcpop.selector;
  t_xmb_list fields = xmb_list_layout(field,0,5,false);
  const int8_t *v = (const int8_t*)&spop.rtcpop.val;
  for (int i=fields.first; i<=fields.last; ++i) {
    const char *label = msgs[lang_id][xmb_clock_labels[i]];
    char number[8];
    if (i<5) npf_snprintf(number,sizeof(number),"%02d",v[i]+(i==0 ? 2000 : 0));
    unsigned symbol = system_clock ? 1+(i==5 ? ICON_DISK : ICON_RECENT) : 0;
    xmb_option_row(frame,label,i<5 ? number : NULL,xmb_row_y(fields,i),i==field,i<5,symbol);
  }
}

static void xmb_picker_choices(void) {
  bool ui = smenu.menu_tab == MENUTAB_UILANG;
  int row = *xmb_system_selector(ui);
  int low = 0, count, focus;
  t_xmb_setting game = {0};
  bool game_page = xmb_game_popup();
  bool nor_only = false;
  xmb_picker.help = false;
  if (xmb_clock_value_open) {
    low = xmb_clock_bound(false);
    count = xmb_clock_bound(true)-low+1;
    focus = xmb_clock_value-low;
  } else if (game_page) {
    game = xmb_game_setting();
    nor_only = spop.pop_num == POPUP_GBA_LOAD && xmb_game_page == XmbGamePatching &&
               spop.selector == GBAInGameMen && !ingame_menu_avail_sdram(&spop.p.load.i) &&
               ingame_menu_avail_flash(&spop.p.load.i);
    xmb_picker.help = nor_only || (xmb_game_page == XmbGameLoading && spop.selector == GBALdSetCheats);
    count = __builtin_popcount(game.mask);
    focus = __builtin_popcount(game.mask & ((1u << xmb_game_value)-1));
  } else {
    count = xmb_system_count(ui,row);
    focus = xmb_system_value;
  }
  int first = MAX(0,MIN(focus-2,count-XmbChoiceRows));
  xmb_picker.count = MIN(count,XmbChoiceRows);
  xmb_picker.focus = focus-first;
  int height = 4+xmb_picker.count*XmbRowStep;
  int bottom = XmbListTop+1+XmbPanelRows*XmbRowStep;
  if (!xmb_picker.phase)
    xmb_picker.top = MAX(XmbListTop-3,MIN(bottom-height,xmb_active_y-3));
  int old_width = xmb_picker.width;
  // 连续滚动时维持已展开的宽度，避免较短的候选项反复挤动左列。
  if (!xmb_picker.phase) xmb_picker.width = 114;
  xmb_picker.anim = 0;
  unsigned mask = game.mask;
  for (int i=0; i<first && mask; ++i) mask &= mask-1;
  for (int i=0; i<xmb_picker.count; ++i) {
    char temp[12], clean[128];
    const char *text;
    int index = first+i+low;
    if (xmb_clock_value_open) {
      npf_snprintf(temp,sizeof(temp),"%02d",index+(spop.rtcpop.selector==0 ? 2000 : 0));
      text = temp;
    } else if (game.mask) {
      unsigned value = __builtin_ctz(mask);
      mask &= mask-1;
      text = game.first_value_message == MSG_PATCH_TYPE0 ?
             patch_option_name(value) : msgs[lang_id][game.first_value_message+value];
      if (nor_only) text = msgs[lang_id][MSG_IGM_NOR_ONLY];
    } else {
      text = xmb_system_choice(ui,row,index,temp);
    }
    text = xmb_value_text(text,clean);
    strbcpy(xmb_choice_text[i],text,sizeof(xmb_choice_text[i]));
    if (!game_page) continue;
    int pixels = font_width(text);
    if (i == xmb_picker.focus) xmb_picker.focus_width = pixels+16;
    int width = (pixels+29)&~1;
    xmb_picker.width = MAX(xmb_picker.width,MIN(144,width));
  }
  if (xmb_picker.width != old_width) xmb_saved_rows = 0;
}

// 系统候选直接占用弹窗内容区，共用原有的候选范围、滚动位置和确认逻辑。
static void orbit_system_choices(volatile uint8_t *frame, unsigned frames) {
  xmb_picker.anim += frames*animspd_lut[anim_speed];
  for (int i=0; i<xmb_picker.count; ++i) {
    int y = XmbListTop+i*XmbRowStep;
    const char *text = xmb_choice_text[i];
    if (i==xmb_picker.focus) {
      orbit_field(frame,24,216,y);
      orbit_arrow(frame,34,y,true);
      draw_scrolling_text(text,frame,48,y,162,&xmb_picker.anim,OrbitInk);
    } else {
      draw_text_idx8_bus16_range(text,(uint8_t *)frame+y*240+48,0,162,240,
                                 menu_theme ? FT_COLOR : OrbitMuted);
    }
  }
}

static void xmb_render_picker(volatile uint8_t *frame, unsigned frames) {
  bool open = xmb_picker_open();
  int step = MAX(1u,frames);
  int height = 4+xmb_picker.count*XmbRowStep;
  if (open) {
    xmb_picker.phase = MIN(XmbChoiceFrames,xmb_picker.phase+step);
  } else {
    xmb_picker.phase = MAX(0,xmb_picker.phase-step);
  }
  if (!xmb_picker.phase) return;
  int left = XmbChoiceFrames-xmb_picker.phase;
  int hidden = xmb_picker.width*left*left/(XmbChoiceFrames*XmbChoiceFrames);
  int x = (OrbitInner-xmb_picker.width+hidden)&~1;
  int top = xmb_picker.top;
  draw_box_full(frame,x,OrbitInner,top,top+height,FG_COLOR,HI_COLOR);
  xmb_picker.anim += frames*animspd_lut[anim_speed];
  for (int i=0; i<xmb_picker.count; ++i) {
    int y = top+3+i*XmbRowStep;
    bool active = i==xmb_picker.focus;
    if (active && open) {
      int start = OrbitInner-xmb_picker.width+6;
      xmb_selection(start,MIN(OrbitInner-6,start+xmb_picker.focus_width),y);
    }
    if (active && !hidden)
      draw_text_ovf_rotate(xmb_choice_text[i],frame,x+14,y,xmb_picker.width-28,&xmb_picker.anim);
    else
      xmb_draw_row(frame,xmb_choice_text[i],x+14,y,OrbitInner-10,active,false);
  }
}

static unsigned xmb_active_depth(void) {
  if (xmb_game_popup())
    return 1 + (xmb_game_page != XmbGameActions) + xmb_game_value_open + xmb_clock_value_open;
  return xmb_system_defaults + xmb_system_value_open + xmb_clock_value_open;
}

static const char *xmb_page_title(void) {
  if (spop.qpop.message)
    return msgs[lang_id][MSG_XMB_CONFIRM];
  if (spop.rtcpop.callback)
    return msgs[lang_id][xmb_clock_value_open ? xmb_clock_labels[spop.rtcpop.selector] : MSG_DEF_RTCVAL];
  if (xmb_game_popup()) {
    static const unsigned pages[] = {
      [XmbGameActions] = MSG_XMB_GAME_ACTIONS, [XmbGameDetails] = MSG_XMB_GAME_DETAILS,
      [XmbGameLoading] = MSG_XMB_GAME_LOADING, [XmbGamePatching] = MSG_XMB_GAME_PATCHES,
    };
    return msgs[lang_id][xmb_game_value_open ? xmb_game_setting().label : pages[xmb_game_page]];
  }
  switch (spop.pop_num) {
    case POPUP_FILE_MGR: return msgs[lang_id][MSG_XMB_FILE_ACTIONS];
    case POPUP_SAVFILE:  return msgs[lang_id][MSG_XMB_SAVE_ACTIONS];
    case POPUP_FWFLASH:  return msgs[lang_id][MSG_FWUPD_MENU];
  }
  if (xmb_system_value_open) {
    bool ui = smenu.menu_tab == MENUTAB_UILANG;
    return msgs[lang_id][xmb_system_options(ui)[*xmb_system_selector(ui)].label];
  }
  if (xmb_system_defaults)
    return msgs[lang_id][MSG_SET_TITL2];
  return xmb_tab_names[lang_getcode()==0x687a][smenu.menu_tab];
}
