// 游戏库共用原有选择索引。位移以 1/16 像素计，过半行时切换实际选中项。
enum { OrbitRow = 19, OrbitPitch = OrbitRow*16, OrbitOpen = 12 };
static int orbit_phase, orbit_dim;
static uint8_t orbit_source, orbit_front, orbit_category;
static bool orbit_via_sys;
static int orbit_turn, orbit_step;
static bool orbit_repeating;
static bool orbit_sheet, orbit_hub;
static unsigned orbit_title_anim;
static uint8_t orbit_rows[3];
static int orbit_offset, orbit_speed, orbit_target;

// Thumb 返回指令借用 r1，两个跨调用的视图判断遵循标准调用约定。
static __attribute__((noipa)) bool orbit_actions(void) {
  return xmb_game_popup() && xmb_game_page == XmbGameActions;
}

static __attribute__((noipa)) bool orbit_library(void) {
  return smenu.menu_tab <= MENUTAB_NORBROWSE && !spop.qpop.message &&
         !spop.rtcpop.callback && (!spop.pop_num || orbit_actions());
}

static int *orbit_selector(void) {
  if (smenu.menu_tab == MENUTAB_ROMBROWSE) return &smenu.browser.selector;
  if (smenu.menu_tab == MENUTAB_NORBROWSE) return &smenu.fbrowser.selector;
  return &smenu.recent.selector;
}

static int orbit_count(void) {
  if (smenu.menu_tab == MENUTAB_ROMBROWSE) return smenu.browser.dispentries;
  if (smenu.menu_tab == MENUTAB_NORBROWSE) return smenu.fbrowser.maxentries;
  return smenu.recent.maxentries;
}

static int orbit_wrap(int index, int count) {
  int value = index % count;
  return value < 0 ? value+count : value;
}

// 顶栏每转过一面用 16 帧。转动中反向操作时，从可见位置接续。
enum { OrbitQuarter = 16 };

static int orbit_first_tab(void) {
  return recent_menu ? MENUTAB_RECENT : MENUTAB_ROMBROWSE;
}

static int orbit_face(int tab) {
  return MIN(tab,MENUTAB_SETTINGS);
}

static void orbit_rotate(unsigned keys) {
  int next = orbit_face(smenu.menu_tab);
  if (next == orbit_front) return;
  int count = MENUTAB_SETTINGS+1-orbit_first_tab();
  int steps = next-orbit_front;
  if (steps*2 > count || (steps*2 == count && (keys & KEY_BUTTL))) steps -= count;
  if (steps*2 < -count) steps += count;
  orbit_turn += steps*OrbitQuarter;
  // 连发每八帧一档。连续点按尚未完成时从当前角度加快到位。
  int distance = orbit_turn<0 ? -orbit_turn : orbit_turn;
  orbit_step = MAX(orbit_repeating ? 2 : 1,(distance+OrbitQuarter-1)/OrbitQuarter);
  orbit_front = next;
}

static void orbit_categories(volatile uint8_t *frame) {
  static const uint8_t icons[] = { ICON_SETTINGS, ICON_UILANG_SETTINGS, ICON_TOOLS, ICON_INFO };
  for (int tab=MENUTAB_SETTINGS; tab<=MENUTAB_INFO; ++tab) {
    int i = tab-MENUTAB_SETTINGS;
    int y = 36+i*24;
    bool active = tab == orbit_category;
    const char *label = xmb_tab_names[lang_getcode()==0x687a][tab];
    if (active) orbit_row_band(frame,y,12,128);
    render_icon(18,y,icons[i]);
    xmb_draw_row(frame,label,40,y,126,active,false);
  }
}

// 竖轴拨轮的横截面有四个标签面，每个角用两块金属斜面过渡。
// 相机距轴心 104，焦距 64。旋转后的坐标保留八位小数。
enum { DrumDistance = 104, DrumFocal = 64, DrumHalf = 40, DrumHeight = 20 };
static uint8_t drum_pixels[DrumHeight][2*DrumHalf] __attribute__((section(".sbss"),aligned(4)));

typedef struct {
  int x, depth, column;
} t_drum_vertex;

static t_drum_vertex orbit_project(int x, int z, int cosine, int sine) {
  int rx = x*cosine + z*sine;
  int depth = (DrumDistance<<8) - (z*cosine - x*sine);
  int offset = (rx*DrumFocal + (rx<0 ? -depth : depth)/2)/depth;
  return (t_drum_vertex){rx,depth,DrumHalf+offset};
}

// 四边形的竖边平行于转轴。将每列的视线与面相交，按实际深度采样纹理。
// Mode 4 第一页的 0x9600..0x9fff 是两页间的空隙，逐列按半字读写。
static volatile uint16_t (*const drum_projection)[2*DrumHalf] =
    (volatile uint16_t (*)[2*DrumHalf])(MEM_VRAM_U8+SCREEN_WIDTH*SCREEN_HEIGHT);

static void orbit_quad(volatile uint16_t *columns, t_drum_vertex a, t_drum_vertex b, int side, int normal) {
  if (b.column <= a.column) return;
  int dx = (b.x-a.x)*2*DrumFocal, dz = b.depth-a.depth;
  int light = (normal>125)+(normal>188)+(normal>234);
  for (int x=a.column; x<b.column; ++x) {
    int ray = 2*(x-DrumHalf)+1;
    int u = (ray*a.depth-2*DrumFocal*a.x)*64/(dx-ray*dz);
    int depth = a.depth+((dz*u)>>6);
    int half = ((8*DrumFocal<<8)+depth/2)/depth;
    columns[x] = (side*64+u) | (light<<8) | (half<<12);
  }
}

// 四面的形状相同。菜单初始化时计算一档的全部视角，逐帧只需选择面并贴图。
static void orbit_project_pose(volatile uint16_t *columns, unsigned phase) {
  // 0 至 90 度的正弦，起止段的角速度较低。
  static const uint16_t sine[] = {0,9,22,44,71,100,128,154,181,204,222,236,246,252,255,256,256};
  int s = sine[phase], c = sine[OrbitQuarter-phase];

  // 从前一面开始。旋转 90 度只需交换正余弦并改变符号。
  int cos_side = s, sin_side = -c;
  for (int side=-1; side<=2; ++side) {
    t_drum_vertex left = orbit_project(-32,40,cos_side,sin_side);
    t_drum_vertex right = orbit_project(32,40,cos_side,sin_side);
    t_drum_vertex bevel = orbit_project(37,37,cos_side,sin_side);
    t_drum_vertex end = orbit_project(40,32,cos_side,sin_side);
    orbit_quad(columns,left,right,side+1,cos_side);
    orbit_quad(columns,right,bevel,3,(cos_side*220-sin_side*132)>>8);
    orbit_quad(columns,bevel,end,3,(cos_side*132-sin_side*220)>>8);
    int prev = cos_side;
    cos_side = -sin_side;
    sin_side = prev;
  }
}

static void orbit_init_wheel(void) {
  dma_memset16(drum_projection,0,OrbitQuarter*2*DrumHalf);
  for (unsigned phase=0; phase<OrbitQuarter; ++phase)
    orbit_project_pose(drum_projection[phase],phase);
}

IWRAM_CODE NOINLINE
static void orbit_wheel(int face, int phase, int first, int count) {
  static const uint16_t steps[] = {0,2048,1024,682,512,409,341,292,256,227,204};
  const uint8_t (*textures[3])[16];
  bool zh = lang_getcode()==0x687a;
  for (int i=0; i<3; ++i) {
    int tab = first+orbit_wrap(face-first+i-1,count);
    textures[i] = skin->faces[zh][tab];
  }
  dma_memset16(drum_pixels,dup8(248),sizeof(drum_pixels)/2);
  for (int x=0; x<2*DrumHalf; ++x) {
    unsigned column = drum_projection[phase][x];
    int half = column>>12;
    if (!half) continue;
    int light = (column>>8)&15;
    int u = column&63;
    int side = (column>>6)&3;
    uint8_t *dst = &drum_pixels[DrumHeight/2-half][x];
    if (side<3) {
      const uint8_t *texture = textures[side][u];
      int stride = steps[half];
      int v = stride/2;
      for (int y=0; y<2*half; ++y,v+=stride) {
        *dst = 224+light*6+texture[v>>8];
        dst += 2*DrumHalf;
      }
    } else if (u>=9 && u<55) {
      // 倒角的防滑槽和橙色定位线随轮体旋转。
      for (int y=0; y<2*half; ++y) {
        int center = y-half;
        if (center==-1 || center==0) *dst = 255;
        else *dst = 249+light+(y%3==0 ? 2 : 0);
        dst += 2*DrumHalf;
      }
    }
  }
}

static void orbit_tabs(volatile uint8_t *frame) {
  int first = orbit_first_tab();
  int count = MENUTAB_SETTINGS+1-first;
  int face = orbit_front - orbit_turn/OrbitQuarter;
  int phase = orbit_turn%OrbitQuarter;
  if (phase<0) {
    phase += OrbitQuarter;
    ++face;
  }
  face = first+orbit_wrap(face-first,count);
  static int cached = -1;
  int pose = ((int)lang_id<<8) | (first<<7) | (face<<4) | phase;
  if (pose != cached) {
    orbit_wheel(face,phase,first,count);
    cached = pose;
  }
  for (int y=0; y<DrumHeight; ++y)
    dma_memcpy32(frame+y*240+80,drum_pixels[y],2*DrumHalf/4);
  if (phase>OrbitQuarter/2) face = face==first ? MENUTAB_SETTINGS : face-1;
  // 驾驶舱右侧四盏位置灯，跟随当前朝前的面。
  for (int i=first; i<=MENUTAB_SETTINGS; ++i) {
    unsigned light = i==face ? 30 : 31;
    volatile uint8_t *p = frame+(2+4*i)*240+182;
    dma_memset16(p,dup8(light),4);
    dma_memset16(p+240,dup8(light),4);
  }
}

static void orbit_focus(int index, int count) {
  *orbit_selector() = orbit_wrap(index,count);
  smenu.anim_state = 0;
  orbit_play(OrbitTick);
}

static unsigned orbit_scroll(unsigned held, unsigned previous, unsigned keys) {
  int count = orbit_count();
  int *selected = orbit_selector();
  int row = orbit_rows[smenu.menu_tab];
  int dir = !!(held & KEY_BUTTDOWN) - !!(held & KEY_BUTTUP);
  unsigned vertical = KEY_BUTTUP | KEY_BUTTDOWN;
  bool edge = (dir < 0 && !row) || (dir > 0 && row == MIN(count,6)-1);
  if (keys & ~vertical || count < 2) {
    if (count && orbit_target)
      *selected = orbit_wrap(*selected+orbit_target/OrbitPitch,count);
    orbit_speed = orbit_offset = orbit_target = 0;
    return keys & ~vertical;
  }
  if (dir && !edge && (keys & vertical)) {
    orbit_rows[smenu.menu_tab] = row+dir;
    orbit_focus(*selected+dir,count);
    orbit_target = orbit_speed = 0;
  } else if (dir && edge && (orbit_speed || (keys & vertical))) {
    // 轻点承诺移动一行。连续按住时按速度推进，松手后短距离滑入整行。
    if ((held & ~previous) & vertical)
      orbit_target += dir*OrbitPitch;
    int speed = MAX(16,dir*orbit_speed);
    if (speed >= 28) orbit_target = 0;
    orbit_speed = dir*MIN(48,speed+1);
    orbit_offset += orbit_speed;
  } else {
    if (orbit_speed && !orbit_target) {
      int end = orbit_offset + 2*orbit_speed;
      if (end > OrbitPitch/2) orbit_target = OrbitPitch;
      if (end < -OrbitPitch/2) orbit_target = -OrbitPitch;
    }
    orbit_speed = 0;
  }
  if (!orbit_speed) {
    int distance = orbit_target-orbit_offset;
    int limit = MAX(16,MIN(48,((distance<0 ? -distance : distance)+3)/4));
    orbit_offset += MAX(-limit,MIN(limit,distance));
  }
  int step = (orbit_offset >= OrbitPitch/2) - (orbit_offset <= -OrbitPitch/2);
  if (step) {
    orbit_offset -= step*OrbitPitch;
    if (orbit_target) orbit_target -= step*OrbitPitch;
    orbit_focus(*selected+step,count);
  }
  return keys & ~vertical;
}

static const char *orbit_entry(int index, unsigned *icon) {
  *icon = 0;
  if (smenu.menu_tab == MENUTAB_ROMBROWSE) {
    const t_centry *e = sdr_state->filefilter[index];
    if (e->isdir) *icon = 1;
    else if (guessicon(e->fname) == ICON_BINFILE) *icon = 2;
    return e->fname;
  }
  if (smenu.menu_tab == MENUTAB_NORBROWSE) {
    const t_flash_game_entry *e = &sdr_state->nordata.games[index];
    return e->game_name+e->bnoffset;
  }
  const t_rentry *e = &sdr_state->rentries[index];
  return e->fpath+e->fname_offset;
}

static void orbit_stamp(volatile uint8_t *dst, unsigned icon) {
  const uint32_t *src = (const uint32_t *)skin->stamps[icon];
  for (int i=0; i<10; ++i) {
    volatile uint32_t *line = (volatile uint32_t *)dst;
    line[0] = *src++;
    line[1] = *src++;
    line[2] = *src++;
    dst += SCREEN_WIDTH;
  }
}

// 列表图标和文字的索引为 33，场景从 36 开始。只将选中条内的前景换成深色。
// 每次比较四个像素，逐字节检测与 33 异或后的零值，保留滚动时穿过选中条的半行字。
IWRAM_CODE NOINLINE
static void orbit_invert_row(volatile uint32_t *line) {
  for (int i=0; i<31; ++i) {
    uint32_t delta = line[i]^0x21212121u;
    uint32_t nonzero = delta | ((delta&0x7f7f7f7fu)+0x7f7f7f7fu);
    line[i] = 0x22222222u | ((~nonzero>>7)&0x01010101u);
  }
}

static void orbit_highlight(volatile uint8_t *frame, int y, int right, bool invert) {
  for (int i=0; i<17; i++) {
    volatile uint8_t *line = frame + (y+i)*240;
    if (invert) {
      orbit_invert_row((volatile uint32_t *)(line+8));
      if (i >= 2) *(volatile uint16_t *)(line+6) = dup8(34);
    }
    int end = right-((i/2)&~1);
    int start = invert ? 132 : 30;
    dma_memset16(line+start,dup8(invert ? 34 : 20),(end-start)/2);
    *(volatile uint16_t *)(line+end+2) = dup8(20);
    *(volatile uint16_t *)(line+end+6) = dup8(FG_COLOR);
  }
}

// 四条深度轨迹共用同一个远景，正反拨动均由当前轴角决定镜头。
enum { OrbitHalf = OrbitQuarter/2, OrbitPath = OrbitHalf-1, OrbitOverview = 4*OrbitPath };
typedef struct {
  uint16_t map[OrbitOverview+1][120][15];
  uint32_t strips[][4];
} t_orbit_camera;

void orbit_camera_rows(volatile uint8_t *dst, const uint16_t *map, const void *strips, unsigned count);

static void orbit_scene(volatile uint8_t *frame, int start, int end, bool covered) {
  int first = orbit_first_tab();
  int phase = orbit_turn%OrbitQuarter;
  int tab = orbit_front-orbit_turn/OrbitQuarter;
  if (phase>OrbitHalf) {
    --tab;
    phase -= OrbitQuarter;
  } else if (phase<-OrbitHalf) {
    ++tab;
    phase += OrbitQuarter;
  }
  tab = first+orbit_wrap(tab-first,MENUTAB_SETTINGS+1-first);
  int depth = phase<0 ? -phase : phase;
  int lines = end-start;
  volatile uint8_t *dst = frame+start*240;
  if (depth) {
    // 与 rom_boot.S 一致，图块库位于资源区后半段。
    const t_orbit_camera *camera = (const t_orbit_camera *)(ROM_ASSETS_U8+0x80000);
    int pose = depth==OrbitHalf ? OrbitOverview : tab*OrbitPath+depth-1;
    orbit_camera_rows(dst,camera->map[pose][start-20],camera->strips,lines*15);
    return;
  }
  const uint8_t *src = skin->scenes[tab][start-20];
  if (covered) {
    for (int y=start; y<end; ++y,src+=240,dst+=240) {
      dma_memcpy32(dst,src,5);
      dma_memcpy32(dst+220,src+220,5);
    }
  } else if (lines&1) {
    dma_memcpy32(dst,src,lines*60);
  } else {
    xmb_copy_background(dst,src,lines*240/32);
  }
}

static void orbit_empty(volatile uint8_t *frame) {
  bool zh = lang_getcode()==0x687a;
  unsigned tab = smenu.menu_tab;
  const char *text;
  if (tab == MENUTAB_RECENT)
    text = zh ? "最近游戏为空" : "No recent games";
  else if (tab == MENUTAB_NORBROWSE)
    text = zh ? "NOR 为空" : msgs[lang_id][MSG_NOR_EMPTY];
  else
    text = zh ? "目录为空" : msgs[lang_id][MSG_BROW_EMPTY];
  unsigned icon = tab==MENUTAB_ROMBROWSE ? 1 : 0;
  xmb_blit_columns((uint8_t *)frame+65*240+64,skin->file_icons[icon],12,20,240);
  dma_memset16(frame+69*240+38,dup8(FG_COLOR),10);
  dma_memset16(frame+69*240+82,dup8(FG_COLOR),10);
  int x = MAX(8,70-(int)font_width(text)/2);
  draw_scrolling_text(text,frame,x,82,140-x,&smenu.anim_state,33);
}

static void orbit_list(volatile uint8_t *frame, int count) {
  if (!count) {
    orbit_empty(frame);
    return;
  }
  int selected = *orbit_selector();
  int row = MIN(orbit_rows[smenu.menu_tab],MIN(6,count)-1);
  orbit_rows[smenu.menu_tab] = row;
  int offset = orbit_offset/16;
  int visible = MIN(6,count);
  for (int i=-(offset<0); i<visible+(offset>0); i++) {
    int index = orbit_wrap(selected-row+i,count);
    int y = 24+i*OrbitRow-offset;
    unsigned icon;
    const char *name = orbit_entry(index,&icon);
    xmb_blit_columns((uint8_t *)frame+(y+4)*240+12,skin->file_icons[icon],12,33,240);
    if (i == row && !offset)
      draw_scrolling_text(name,frame,29,y,102,&smenu.anim_state,33);
    else
      draw_text_idx8_bus16_range(name,(uint8_t *)frame+y*240+29,0,102,240,33);
  }
  // 上下各多绘一项，覆盖裁切区，保留正好六行的滚动窗口。
  if (offset) {
    int bottom = 23+visible*OrbitRow;
    orbit_scene(frame,20,23,false);
    orbit_scene(frame,bottom,MIN(140,bottom+20),false);
  }
  orbit_highlight(frame,24+row*OrbitRow,156,true);
}

static void orbit_footer(volatile uint8_t *frame, int count) {
  bool zh = lang_getcode()==0x687a;
  char counter[24];
  npf_snprintf(counter,sizeof(counter),"%02d / %02d",count ? *orbit_selector()+1 : 0,count);
  uint8_t *line = (uint8_t *)frame + 143*240;
  draw_text_idx8_bus16(zh ? "切换" : "Tab",line+40,240,33);
  draw_text_idx8_bus16(zh ? "打开" : "Open",line+93,240,33);
  if (count>=100)
    npf_snprintf(counter,sizeof(counter),"%d/%d",*orbit_selector()+1,count);
  int width = font_width(counter);
  if (width>56) {
    for (int y=144; y<=156; ++y) dma_memset16(frame+y*240+128,dup8(32),23);
  }
  draw_text_idx8_bus16(counter,line+232-width,240,33);
}

static void orbit_panel(volatile uint8_t *frame) {
  static const uint8_t widths[] = {0,12,40,76,98};
  static const uint8_t heights[] = {0,1,1,2,3,7,15,27,39,47,51,53,54};
  int w = orbit_phase < 5 ? widths[orbit_phase] : 104;
  int h = heights[orbit_phase];
  int top = 80-h, bottom = 80+h;
  if (orbit_phase >= 5) {
    const uint8_t *src = skin->panel+(54-h)*208;
    for (int y=top; y<bottom; ++y,src+=208) {
      xmb_copy_background(frame+y*240+16,src,6);
      dma_memcpy32(frame+y*240+208,src+192,4);
    }
  } else {
    for (int y=top; y<bottom; ++y)
      dma_memset16(frame+y*240+120-w,dup8(FG_COLOR),w);
  }
  if (orbit_phase != OrbitOpen) {
    dma_memset16(frame+top*240+120-w,dup8(20),w);
    dma_memset16(frame+(bottom-1)*240+120-w,dup8(20),w);
  }
  if (!orbit_actions()) return;
  bool tf = spop.pop_num == POPUP_GBA_LOAD;
  bool write = spop.pop_num == POPUP_GBA_NORWRITE;
  const t_load_gba_info *info = tf ? &spop.p.load.i : write ? &spop.p.norwr.i : NULL;
  const unsigned actions[] = {
    write ? MSG_XMB_GAME_WRITE : MSG_XMB_GAME_START, MSG_XMB_GAME_DETAILS,
    write ? MSG_XMB_GAME_PATCHES : MSG_XMB_GAME_LOADING, MSG_XMB_GAME_PATCHES
  };
  for (unsigned i=0; i<(tf ? 4 : 3); ++i) {
    int y = 52+i*19;
    if (y<=top || y+17>=bottom) continue;
    bool active = xmb_game_action == i;
    if (active) orbit_highlight(frame,y,138,false);
    unsigned icon = write && i==2 ? 3 : i;
    orbit_stamp(frame+(y+4)*240+36,icon*2+active);
    const char *text = msgs[lang_id][actions[i]];
    if (lang_getcode()==0x6e65) {
      static const char *const labels[] = {"Start", "Details", "Loading", "Patches"};
      text = write && !i ? "Write NOR" : labels[icon];
    }
    if (active)
      draw_scrolling_text(text,frame,53,y,77,&spop.anim,29);
    else
      draw_text_idx8_bus16_range(text,(uint8_t *)frame+y*240+53,0,77,240,21);
  }
  if (orbit_phase != OrbitOpen) return;
  const char *name = info ? info->romfn : spop.p.norld.e->game_name;
  draw_scrolling_text(file_basename(name),frame,44,28,138,&orbit_title_anim,21);
  char size[16];
  if (info) npf_snprintf(size,sizeof(size),"%u MB",(unsigned)((info->romfs+0xfffff)>>20));
  else strcpy(size,"NOR");
  draw_text_idx8_bus16(size,(uint8_t *)frame+114*240+176-font_width(size)/2,240,21);
  dma_memset16(frame+141*240,dup8(29),240*19/2);
  if (tf && ingame_menu_avail_flash(info) && !ingame_menu_avail_sdram(info))
    draw_scrolling_text(msgs[lang_id][MSG_IGM_NOR_INFO],frame,8,143,224,&spop.anim,21);
  else
    draw_text_idx8_bus16(lang_getcode()==0x687a ? "B 返回    A 确认" : "B Back    A Select",
                         (uint8_t *)frame+143*240+10,240,21);
}

static void orbit_backdrop(volatile uint8_t *frame, bool covered) {
  if (orbit_turn>0) orbit_turn = MAX(0,orbit_turn-orbit_step);
  else if (orbit_turn<0) orbit_turn = MIN(0,orbit_turn+orbit_step);
  set_supercard_mode(MAPPED_SDRAM,true,false);
  orbit_scene(frame,20,140,covered);
  // SYS 切换时只显示其基地背景，文件名只随游戏库页面绘制。
  if (!covered && smenu.menu_tab<=MENUTAB_NORBROWSE)
    orbit_list(frame,orbit_count());
  xmb_copy_background(frame,skin->header,20*240/32);
  if (!covered) {
    xmb_copy_background(frame+140*240,skin->footer,20*240/32);
    if (smenu.menu_tab<=MENUTAB_NORBROWSE) orbit_footer(frame,orbit_count());
  }
  orbit_clock(frame);
  orbit_tabs(frame);
  set_supercard_mode(MAPPED_SDRAM,true,true);
}

static void orbit_frame(volatile uint8_t *frame, int half, int height) {
  int center = orbit_hub ? 70 : 120;
  if (orbit_hub) {
    half = (half*64/108)&~1;
    height = (height*52+59)/60;
  }
  int left = center-half, top = 80-height, bottom = 80+height;
  for (int y=top; y<bottom; ++y) {
    int inset = MAX(0,6-MIN(y-top,bottom-1-y)) & ~1;
    int x = left+inset;
    volatile uint8_t *line = frame+y*240;
    unsigned ink = y==top || y==bottom-1 ? 20 : FG_COLOR;
    if (y==top || y==bottom-1) {
      dma_memset16(line+x,dup8(ink),half-inset);
    } else {
      if (orbit_hub) {
        if (menu_theme) dma_memset16(line+x,dup8(BG_COLOR),half-inset);
      } else if (!xmb_reuse_options || y<44 || (y>=xmb_active_y-1 && y<=xmb_active_y+16)) {
        dma_memset16(line+x,dup8(y<42 ? HI_COLOR : BG_COLOR),half-inset);
      }
      *(volatile uint16_t *)(line+x) = dup8(y-top<18 ? 20 : ink);
      *(volatile uint16_t *)(line+center*2-2-x) = dup8(bottom-y<19 ? 20 : ink);
    }
  }
}

static void orbit_system_footer(volatile uint8_t *frame) {
  bool zh = lang_getcode()==0x687a;
  bool picking = xmb_picker_open();
  bool ui = smenu.menu_tab==MENUTAB_UILANG;
  bool fields = ui || smenu.menu_tab==MENUTAB_SETTINGS;
  bool clock = spop.rtcpop.callback != NULL;
  bool expand = clock ? spop.rtcpop.selector<5 :
                fields && xmb_system_count(ui,*xmb_system_selector(ui));
  const char *back = picking ? (zh ? "取消" : "Cancel") : (zh ? "返回" : "Back");
  const char *accept = !picking && expand ? (zh ? "展开" : "Open") : (zh ? "确认" : "OK");
  uint8_t *line = (uint8_t *)frame+143*240;
  if (smenu.menu_tab==MENUTAB_INFO) {
    draw_scrolling_text(msgs[lang_id][enable_flashing ? MSG_FWUP_ENABLED : MSG_FWUP_HOTKEY],
                        frame,8,143,146,&smenu.anim_state,21);
  } else {
    for (int i=0; i<2; ++i) {
      int x = 8+i*70;
      for (int j=1; j<15; ++j)
        dma_memset16(line+x+j*240,dup8(OrbitBand),7);
      draw_text_idx8_bus16(i ? "A" : "B",line+x+3,240,21);
      draw_text_idx8_bus16(i ? accept : back,line+x+18,240,21);
    }
  }
  if (!picking && !clock && !xmb_system_defaults)
    draw_text_idx8_bus16(zh ? "L/R 切页" : "L/R Page",line+164,240,OrbitMuted);
}

static void orbit_page(volatile uint8_t *frame) {
  bool system = smenu.menu_tab >= MENUTAB_SETTINGS;
  bool tabs = xmb_game_popup() && !xmb_game_value_open;
  if (!orbit_hub && !spop.qpop.message) {
    for (int j=0; j<10; ++j) {
      volatile uint8_t *p = frame+(26+j)*240+26-(j/2 & ~1);
      *(volatile uint16_t *)p = dup8(30);
      *(volatile uint16_t *)(p+4) = dup8(30);
    }
    draw_text_ovf(xmb_page_title(),frame,38,23,tabs ? 142 : 178);
    if (tabs) draw_text_idx8_bus16("L/R",(uint8_t *)frame+23*240+192,240,FT_COLOR);
    dma_memset16(frame+41*240+14,dup8(FG_COLOR),106);
  }
  dma_memset16(frame+140*240,dup8(29),20*240/2);
  if (system && !spop.qpop.message)
    orbit_system_footer(frame);
  else
    draw_text_idx8_bus16(lang_getcode()==0x687a ? "B 返回    A 确认" : "B Back    A Select",
                         (uint8_t *)frame+143*240+10,240,21);
}

// 两种弹窗共享同一条时间曲线。直接折返时从当前展开程度继续。
static bool orbit_draw(volatile uint8_t *frame, unsigned frames) {
  bool home = orbit_library() && !spop.pop_num;
  if (smenu.menu_tab <= MENUTAB_NORBROWSE) orbit_source = smenu.menu_tab;
  if (home) {
    orbit_phase = MAX(0,orbit_phase-(orbit_phase>5 ? 2 : 1));
    smenu.anim_state += frames*animspd_lut[anim_speed];
  } else {
    orbit_sheet = !orbit_library();
    orbit_hub = smenu.menu_tab==MENUTAB_SYS;
    orbit_phase = MIN(OrbitOpen,orbit_phase+1);
  }
  bool full = orbit_sheet && orbit_phase == OrbitOpen;
  orbit_backdrop(frame,full && smenu.menu_tab!=MENUTAB_SYS);
  if (!orbit_phase) return false;
  if (orbit_sheet) {
    static const uint8_t width[] = {0,12,40,76,98,108};
    static const uint8_t height[] = {0,1,1,2,3,8,17,30,43,52,57,59,60};
    orbit_frame(frame,width[MIN(5,orbit_phase)],height[orbit_phase]);
  } else {
    set_supercard_mode(MAPPED_SDRAM,true,false);
    orbit_panel(frame);
    set_supercard_mode(MAPPED_SDRAM,true,true);
    if (!home) {
      spop.anim += frames*animspd_lut[anim_speed];
      orbit_title_anim += frames*animspd_lut[anim_speed];
    }
  }
  return full;
}

static void orbit_palette(int level) {
  if (orbit_hub) level = 0;
  if (level == orbit_dim) return;
  set_supercard_mode(MAPPED_SDRAM,true,false);
  dma_memcpy16(&MEM_PALETTE[32],level ? skin->dim[level-1] : skin->bgpal,128);
  set_supercard_mode(MAPPED_SDRAM,true,true);
  orbit_dim = level;
}

// 读盘期间只使用已就位的显存资源。VBlank 更新精灵，不改卡带映射、不占用读盘 DMA。
static volatile unsigned orbit_power;
static unsigned ignition_frame;

static void orbit_ship(int x, int y) {
  MEM_OAM[0] = (y&255) | 0x2300;
  MEM_OAM[1] = (x&511) | 0xc000;
  MEM_OAM[2] = 512;
}

// 蓄力时每台引擎只用一块火焰精灵。缩放围绕精灵中心，位置补偿让火焰根部固定在喷口。
static void orbit_pulse(int x, int y, unsigned t) {
  static const uint8_t cycle[] = {0,1,2,3,4,4,4,3,3,2,2,1,1,0,0,0};
  static const uint16_t scale[] = {0,1024,512,341,256};
  int size = cycle[t&15];
  MEM_OAM[19] = MEM_OAM[31] = scale[size];
  for (int i=0; i<2; ++i) {
    volatile uint16_t *jet = MEM_OAM+4*(1+i);
    int tx = x+48+8*i, ty = y+66+6*i;
    jet[0] = size ? ((ty-8+size)&255) | 0x2100 : 0x0200;
    jet[1] = ((tx-8-7*size/4)&511) | 0x4200;
    jet[2] = 512+128;
  }
}

static void orbit_exhaust(int x, int y, int length) {
  for (int i=0; i<2; ++i) {
    int tx = x+48+8*i, ty = y+66+6*i;
    for (int j=0; j<12; ++j) {
      volatile uint16_t *jet = MEM_OAM+4*(1+i*12+j);
      jet[0] = j<length ? ((ty-4+5*j)&255) | 0x2000 : 0x0200;
      jet[1] = ((tx-15-10*j)&511) | 0x4000;
      jet[2] = 512+128;
    }
  }
}

void orbit_flight_vblank(void) {
  unsigned power = orbit_power;
  if (!power) return;
  static const int8_t shake[] = {0,-1,1,0,1,-1,0,1};
  unsigned t = frame_count-ignition_frame;
  int amplitude = power>5 ? 2 : 1;
  int x = 51 + shake[t&7]*amplitude;
  int y = 8 + shake[(t*3+1)&7]*amplitude;
  orbit_engine_pitch(1030+power*78+MIN(96,t*3)+shake[t&7]*9);
  orbit_ship(x,y);
  orbit_pulse(x,y,t);
  MEM_PALETTE[257] = power<4 ? RGB2GBA(0x842d28) : RGB2GBA(0x214399);
  MEM_PALETTE[258] = power<4 ? RGB2GBA(0xff9321) : RGB2GBA(0x257fff);
  MEM_PALETTE[259] = power<4 ? RGB2GBA(0xffe38a) : RGB2GBA(0x50ecff);
  MEM_PALETTE[260] = RGB2GBA(0xffffff);

  // 航道中的光点向喷口汇聚。使用尾焰之后的独立小精灵，不触碰音频缓冲。
  static const int8_t rays[][2] = {
    {-36,5},{-25,-26},{-15,25},{-22,15},{-30,-13},{-5,23},
    {-33,20},{-6,-26},{-36,-2},{-13,-19},{-22,24},{-32,-18}
  };
  for (unsigned i=0; i<12; ++i) {
    unsigned radius = 15-((t+7*i)&15);
    volatile uint16_t *spark = MEM_OAM+4*(25+i);
    spark[0] = ((y+65+(rays[i][1]*(int)radius>>2))&255)|0x2000;
    spark[1] = (x+48+(rays[i][0]*(int)radius>>2))&511;
    spark[2] = 512+500;
  }
}

static void orbit_vblank(void) {
  while (REG_VCOUNT>=160) {}
  while (REG_VCOUNT<160) {}
}

static void orbit_ignite(void) {
  set_supercard_mode(MAPPED_SDRAM,true,false);
  dma_memcpy32(MEM_VRAM_U8+framen*0xa000,skin->sky,sizeof(skin->sky)/4);
  dma_memcpy32(MEM_VRAM_OBJS,skin->ship,sizeof(skin->ship)/4);
  dma_memcpy16(&MEM_PALETTE[256+32],skin->bgpal,128);
  set_supercard_mode(MAPPED_SDRAM,true,true);
  orbit_play(OrbitLaunch);
  orbit_engine_start();
  // 启动音效占用 OBJ 的第 136..499 个 32 字节块。
  volatile uint16_t *spark = (volatile uint16_t *)(MEM_VRAM_OBJS+16000);
  dma_memset16(spark,0,32);
  spark[13] = 0x0100;
  spark[17] = 0x0301;
  spark[18] = 0x0001;
  spark[21] = 0x0100;
  orbit_vblank();
  orbit_palette(0);
  dma_memset16(MEM_OAM,0,256);
  MEM_OAM[3] = MEM_OAM[15] = 160;
  ignition_frame = frame_count;
  orbit_power = 1;
  orbit_flight_vblank();
  REG_DISPCNT = (REG_DISPCNT & ~0x10) | (framen<<4);
  framen ^= 1;
}

static void orbit_cancel(void) {
  orbit_power = 0;
  orbit_engine_stop();
  xmb_audio_stop();
  dma_memset16(MEM_OAM,0,256);
  set_supercard_mode(MAPPED_SDRAM,true,false);
  dma_memcpy32(MEM_VRAM_OBJS,skin->icons,sizeof(skin->icons)/4);
  dma_memcpy16(&MEM_PALETTE[256],skin->objpal,64);
  set_supercard_mode(MAPPED_SDRAM,true,true);
}

void orbit_depart(void) {
  // 短加载和 NOR 也播放完整的点火起音，长加载则直接衔接喷射段。
  orbit_power = 8;
  unsigned elapsed = frame_count-ignition_frame;
  for (unsigned i=elapsed; i<23; ++i) orbit_vblank();
  orbit_power = 0;
  orbit_engine_stop();
  dma_memset16(MEM_OAM+25*4,0,12*4);
  orbit_thrust();
  for (int i=0; i<29; ++i) {
    orbit_vblank();
    int d = i*i/2;
    orbit_ship(51+d,8-d/2);
    orbit_exhaust(51+d,8-d/2,MIN(8,2+i));
    if (i==1) {
      REG_BLDCNT = 0x0094;
      REG_BLDY = 6;
    }
    if (i==4) {
      REG_BLDY = 0;
      REG_BLDCNT = 0x1f40;
    }
  }
}

static void orbit_progress(unsigned done, unsigned total) {
  if (done==total) orbit_depart();
  else orbit_power = 1+7*done/total;
}
