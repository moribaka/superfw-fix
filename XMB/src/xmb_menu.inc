// SuperChis 主菜单皮肤。图像由原资源表载入 SDRAM，文件和选项沿用固件状态。
typedef struct {
  uint8_t background[240*160];
  uint16_t bgpal[192], objpal[64];
  uint8_t icons[3*17][256];
  char tab_names[2][MENUTAB_MAX][16];
  uint8_t info_logo[7][31];
} t_xmb_skin;
static const t_xmb_skin *skin;
static char xmb_tab_names[2][MENUTAB_MAX][16] __attribute__((aligned(4)));
enum { XmbTabLeft = 18, XmbTabStep = 38, XmbTabLastSlot = 5, XmbTabUnderlineY = 45 };
static int xmb_tab_slot, xmb_focus_offset, xmb_slide;
static uint32_t xmb_clock_start, xmb_clock_setting;

// 位移用 1/16 像素保存。每次显示最多补两个时钟步，避免丢帧后突然追上目标。
static int xmb_step_motion(int pos, int goal, int *velocity, unsigned ticks) {
  for (unsigned i=0; i<MIN(ticks,2u); ++i) {
    int delta = goal-pos;
    *velocity = (*velocity + delta)/5;
    *velocity = MAX(-128, MIN(128,*velocity));
    if (!*velocity && delta)
      *velocity = delta;
    pos += *velocity;
  }
  return pos;
}

static int xmb_tab_velocity, xmb_focus_velocity;

void xmb_copy_background(volatile void *target, const void *source, unsigned blocks);
static const char *xmb_page_title(void);
static bool xmb_game_popup(void);
static bool xmb_show_options(void);
static bool xmb_picker_open(void);
static bool xmb_reuse_options;
static unsigned xmb_saved_rows;
static int xmb_active_y;

// 一对扫描行正好 15 个块。音效 DMA 播放期间沿用 CPU 读卡带的路径。
static void xmb_restore_lines(volatile uint8_t *frame, unsigned y, unsigned lines) {
  unsigned offset = y*SCREEN_WIDTH;
  if (REG_IE & XMB_AUDIO_IRQ)
    xmb_copy_background(frame+offset,skin->background+offset,lines*SCREEN_WIDTH/32);
  else
    dma_memcpy32(frame+offset,skin->background+offset,lines*SCREEN_WIDTH/4);
}

static void xmb_background(volatile uint8_t *frame, unsigned frames) {
  // 分类图标在 OAM 中移动。画面中第 18 至 43 行只需在弹窗或主题覆盖后恢复。
  bool tabs = !spop.qpop.message && (!spop.pop_num || xmb_game_popup());
  set_supercard_mode(MAPPED_SDRAM, true, false);
  if (menu_theme) {
    xmb_restore_lines(frame,0,16);
  } else if (tabs && (xmb_clean_tabs & (1u << framen)) && !xmb_reuse_options) {
    xmb_restore_lines(frame,0,18);
    xmb_restore_lines(frame,44,SCREEN_HEIGHT-44);
  } else if (xmb_reuse_options) {
    xmb_restore_lines(frame,0,46);
    xmb_restore_lines(frame,xmb_active_y-1,18);
  } else {
    xmb_restore_lines(frame,0,SCREEN_HEIGHT);
  }
  set_supercard_mode(MAPPED_SDRAM, true, true);
  if (tabs && !menu_theme) xmb_clean_tabs |= 1u << framen;
  else xmb_clean_tabs = 0;
  // 使用其他原版主题时，保留其文字与背景的配色。
  if (menu_theme) {
    dma_memset16(frame+16*240,dup8(BG_COLOR),240*(xmb_reuse_options ? 30 : 144)/2);
    if (xmb_reuse_options)
      dma_memset16(frame+(xmb_active_y-1)*240,dup8(BG_COLOR),240*18/2);
  }
  if (xmb_clock_setting!=rtcvalue_default) {
    xmb_clock_start=frame_count;
    xmb_clock_setting=rtcvalue_default;
  }
  uint32_t elapsed=frame_count-xmb_clock_start;
  t_dec_date date;
  timestamp2date(rtcvalue_default+(uint32_t)(((uint64_t)elapsed*280896)>>24), &date);
  char time[6]={'0'+date.hour/10,'0'+date.hour%10,':','0'+date.min/10,'0'+date.min%10,0};
  draw_text_idx8_bus16(time,(uint8_t*)frame+240*2+199,240,21);
  bool game_pages = xmb_game_popup() && xmb_game_page != XmbGameActions && !xmb_game_value_open;
  draw_text_ovf(xmb_page_title(),frame,8,2,game_pages ? 140 : 184);
  if (game_pages)
    draw_text_idx8_bus16("L/R",(uint8_t*)frame+240*2+158,240,menu_theme ? FT_COLOR : 20);
  if (!tabs) return;
  int tab=smenu.menu_tab;
  int first=(recent_menu && smenu.recent.maxentries) ? MENUTAB_RECENT : MENUTAB_ROMBROWSE;
  xmb_slide = xmb_step_motion(xmb_slide,0,&xmb_tab_velocity,frames);
  xmb_focus_offset = xmb_step_motion(xmb_focus_offset,0,&xmb_focus_velocity,frames);
  int focus_x=XmbTabLeft+xmb_tab_slot*XmbTabStep+xmb_focus_offset/16;
  dma_memset16(frame+XmbTabUnderlineY*240+(focus_x & ~1),dup8(20),10);
  for (int slot=-1;slot<=XmbTabLastSlot+1;slot++) {
    int x=XmbTabLeft+slot*XmbTabStep+xmb_slide/16;
    if (x<=-16 || x>=SCREEN_WIDTH) continue;
    int index=tab+slot-xmb_tab_slot;
    if (index>=first && index<MENUTAB_MAX)
      render_icon(x & 511,28,ICON_RECENT+index+(slot==xmb_tab_slot ? 17 : 0));
  }
}

enum { XmbPaneText = 104, XmbRootText = 36, XmbGameText = 14, XmbParentText = 12,
       XmbFileText = 42, XmbFileIconGap = 24, XmbFileParent = 8 };
enum { XmbRowTop = 56, XmbRowStep = 18, XmbPanelRows = 6,
       XmbListTop = XmbTabUnderlineY + 4, XmbListBottom = SCREEN_HEIGHT - 17 };
enum { XmbColumnFrames = 12 };

typedef struct {
  char text[48];
  uint8_t y, selected, symbol, file;
} t_xmb_column_row;

typedef struct {
  t_xmb_column_row rows[XmbPanelRows];
  uint8_t count, pitch;
} t_xmb_column;

static t_xmb_column xmb_column, xmb_parent;
// 进入时暂存祖父列，退出时暂存子列，两个方向共用一个过渡缓冲。
static t_xmb_column xmb_previous __attribute__((section(".sbss")));
static unsigned xmb_depth;
static int xmb_slide_dir, xmb_camera, xmb_camera_from, xmb_camera_goal;
static unsigned xmb_column_frame;
static unsigned xmb_exit_x;
static int xmb_column_x, xmb_parent_x, xmb_older_x;

// 与目录光标历史同深，只存屏幕上的六行，目录切换后 SDRAM 里的文件表会被重用。
enum { XmbFolderHistory = sizeof(smenu.browser.selhist)/sizeof(smenu.browser.selhist[0]) };
static t_xmb_column xmb_folders[XmbFolderHistory] __attribute__((section(".sbss")));
static unsigned xmb_folder_count;
static int xmb_folder_exit;

// 标签切换时仅移动两页的前景，背景始终使用屏幕坐标。
typedef struct {
  unsigned tab, page, action, selector, anim;
} t_xmb_view;

static struct {
  t_xmb_view previous;
  int direction, remaining;
  unsigned tick;
  unsigned short value_width[2*XmbPanelRows];
} xmb_page_motion;

static t_xmb_view xmb_current_view(void) {
  return (t_xmb_view){smenu.menu_tab,xmb_game_page,xmb_game_action,spop.selector,
                      xmb_game_popup() ? spop.anim : smenu.anim_state};
}

static void xmb_start_page(t_xmb_view previous, int direction) {
  bool reverse = xmb_page_motion.remaining && direction != xmb_page_motion.direction;
  xmb_page_motion.tick = reverse ? 11-xmb_page_motion.tick : 0;
  xmb_page_motion.previous = previous;
  xmb_page_motion.direction = direction;
  xmb_page_motion.remaining = SCREEN_WIDTH;
  memset(xmb_page_motion.value_width,0,sizeof(xmb_page_motion.value_width));
}

static void xmb_advance_page(unsigned frames) {
  static const uint8_t travel[] = {0,8,24,48,80,116,152,184,208,224,236,240};
  unsigned tick = MIN(sizeof(travel)-1,xmb_page_motion.tick+MAX(1u,frames));
  xmb_page_motion.tick = tick;
  xmb_page_motion.remaining = SCREEN_WIDTH-travel[tick];
}

static void xmb_slide_icons(unsigned first) {
  for (unsigned i=first; i<objnum; ++i)
    fobjs[i].x = (fobjs[i].x+xmb_page_x)&511;
}

typedef struct {
  int origin, first, last;
} t_xmb_list;

static int xmb_row_y(t_xmb_list list, int row) {
  return list.origin + row*XmbRowStep;
}

static struct {
  int direction, first, offset, from_first, from_offset;
  unsigned started, tick;
} xmb_scroll;

// 右侧面板保留可见候选项，收回动画期间继续绘制原列表。
enum { XmbChoiceRows = XmbPanelRows, XmbChoiceFrames = 9 };
// 选项值来自内置语言表、热键、目录常量和时间，当前最长译文为 37 字节。
enum { XmbChoiceBytes = 64 };
static char xmb_choice_text[XmbChoiceRows][XmbChoiceBytes] __attribute__((section(".sbss")));
static struct {
  int count, focus, width, focus_width, top, phase;
  unsigned anim;
  bool help;
} xmb_picker;

static void xmb_scroll_input(int direction) {
  xmb_scroll.direction = direction;
  xmb_scroll.from_first = xmb_scroll.first;
  xmb_scroll.from_offset = xmb_scroll.offset;
  xmb_scroll.started = frame_count;
}

static t_xmb_list xmb_list_layout(int focus, int low, int high, bool parent) {
  static const uint8_t glide[] = {13, 9, 5, 2};
  // 列表贴顶排满。首尾只移动选框，中间滚动时用首个可见项目计算位移。
  int first = MAX(low,MIN(focus-2,high-XmbPanelRows+1));
  int offset = 0;
  if (!parent) {
    unsigned tick = xmb_scroll.tick;
    if (xmb_scroll.direction && tick < sizeof(glide)) {
      int from = xmb_scroll.from_offset + (first - xmb_scroll.from_first) * XmbRowStep;
      offset = MAX(-XmbRowStep, MIN(XmbRowStep, from)) * glide[tick] / 16;
    }
    xmb_scroll.first = first;
    xmb_scroll.offset = offset;
  }
  int origin = XmbListTop + offset - first*XmbRowStep;
  t_xmb_list list = {origin, MAX(low,(XmbListTop-origin+XmbRowStep-1)/XmbRowStep),
                     MIN(high,(XmbListBottom-origin)/XmbRowStep)};
  return list;
}

// 两边按半字镜像写入。圆角落在奇数列时保留外侧的背景像素。
static void xmb_frame_edges(volatile uint16_t *line, int width, int row, unsigned rim) {
  static const uint8_t inset[] = {6, 3, 2, 1, 1, 0};
  int x = inset[MIN(row,5)];
  volatile uint16_t *left = line + x/2;
  volatile uint16_t *right = line + (width-1-x)/2;
  if (x & 1) {
    *left = (*left & 0xff) | (rim << 8);
    *right = (*right & 0xff00) | rim;
    ++left;
    --right;
  }
  *left = rim | (FG_COLOR << 8);
  *right = (rim << 8) | FG_COLOR;
}

// 每一帧只画一个选框。当前页先提交目标，右侧候选打开时接管目标。
typedef struct {
  int left, right, y;
} t_xmb_focus;
static t_xmb_focus xmb_focus, xmb_goal;

static void xmb_selection(int left, int right, int y) {
  xmb_goal = (t_xmb_focus){MAX(0,left),MIN(SCREEN_WIDTH,right),y};
}

static void xmb_center_selection(const char *label, int y) {
  int half = (int)font_width(label)/2+9;
  half = MIN(100,half);
  xmb_selection(120-half,120+half,y);
}

static int xmb_follow(int pos, int dest) {
  int delta = dest-pos;
  return pos + (delta + (delta > 0 ? 1 : -1))/2;
}

static void xmb_draw_focus(volatile uint8_t *frame) {
  if (!xmb_goal.y || spop.alert_msg) {
    xmb_focus.y = 0;
    return;
  }
  if (!xmb_focus.y) {
    xmb_focus = xmb_goal;
  } else {
    xmb_focus.left = xmb_follow(xmb_focus.left,xmb_goal.left);
    xmb_focus.right = xmb_follow(xmb_focus.right,xmb_goal.right);
    xmb_focus.y = xmb_follow(xmb_focus.y,xmb_goal.y);
  }
  int left = xmb_focus.left & ~1;
  int right = (xmb_focus.right+1) & ~1;
  int y = xmb_focus.y;
  if (right-left < 16) return;
  // 只复用下一次会完整擦除选框的后台页，避免跨行移动留下残影。
  if (y < 45) xmb_clean_tabs = 0;
  if (y != xmb_active_y && (xmb_picker.phase != XmbChoiceFrames ||
      left < SCREEN_WIDTH-xmb_picker.width || y < xmb_picker.top+1 ||
      y+16 >= xmb_picker.top+4+xmb_picker.count*XmbRowStep))
    xmb_saved_rows &= ~(1u << framen);
  unsigned rim = menu_theme ? FT_COLOR : 20;
  volatile uint8_t *top = frame + (y-1)*SCREEN_WIDTH + left;
  int width = right-left;
  for (int i=0; i<XmbRowStep/2; ++i) {
    volatile uint16_t *upper = (volatile uint16_t*)(top+i*SCREEN_WIDTH);
    volatile uint16_t *lower = (volatile uint16_t*)(top+(XmbRowStep-1-i)*SCREEN_WIDTH);
    if (!i) {
      dma_memset16(upper+3,dup8(rim),width/2-6);
      dma_memset16(lower+3,dup8(rim),width/2-6);
    } else {
      xmb_frame_edges(upper,width,i,rim);
      xmb_frame_edges(lower,width,i,rim);
    }
  }
  // 切换选项时，亮线沿上边缘扫过一遍。
  if (!menu_theme && xmb_scroll.tick < 16 && width >= 44) {
    int shine = 6 + ((width-36)*xmb_scroll.tick/15 & ~1);
    dma_memset16(top+shine,dup8(21),12);
  }
}

// 打开下一层时定下纸面坐标，返回途中沿用同一列宽。
static uint16_t xmb_origins[5] = {XmbRootText};
static int xmb_target_x;
#define xmb_world_x(depth) xmb_origins[(depth)]

static unsigned xmb_column_pitch(void) {
  unsigned width = XmbPaneText-XmbParentText;
  for (unsigned i=0; i<xmb_column.count; ++i) {
    const t_xmb_column_row *r = &xmb_column.rows[i];
    unsigned indent = r->file ? XmbFileText - XmbRootText : 0;
    unsigned pixels = font_width(r->text);
    unsigned available = SCREEN_WIDTH - (xmb_depth ? XmbPaneText : xmb_world_x(0));
    width = MAX(width, MIN(available, indent+pixels) + (r->symbol && !r->file ? 24 : 8));
  }
  return width;
}

static void xmb_move_folder(bool enter) {
  // 以新目录为原点平移坐标系。途中反向时从已经走过的距离折返。
  if (enter) {
    if (xmb_folder_count == XmbFolderHistory) {
      memmove(xmb_folders,xmb_folders+1,sizeof(xmb_folders)-sizeof(xmb_folders[0]));
      --xmb_folder_count;
    }
    t_xmb_column *parent = &xmb_folders[xmb_folder_count++];
    *parent = xmb_column;
    unsigned pitch = XmbPaneText-XmbParentText;
    for (unsigned i=0; i<parent->count; ++i) {
      char *name = parent->rows[i].text;
      unsigned pixels = font_width(name);
      pitch = MAX(pitch,pixels+XmbFileText);
      if (pixels > 76) {
        unsigned len = font_width_cap(name,76-THREEDOTS_WIDTH);
        memcpy(name+MIN(len,sizeof(parent->rows[i].text)-4),"...",4);
      }
    }
    parent->pitch = MIN(pitch,116u);
    xmb_camera -= parent->pitch;
    xmb_folder_exit = 0;
  } else {
    xmb_previous = xmb_column;
    xmb_folder_exit = xmb_folder_count ? xmb_folders[--xmb_folder_count].pitch : XmbPaneText;
    xmb_camera += xmb_folder_exit;
  }
  xmb_camera_from = xmb_camera;
  xmb_column_frame = 0;
  xmb_slide_dir = 0;
}

static void xmb_begin_column(unsigned depth) {
  xmb_scroll.tick = frame_count - xmb_scroll.started;
  int target = depth ? XmbPaneText : XmbRootText;
  if (!depth && smenu.menu_tab == MENUTAB_ROMBROWSE && xmb_folder_count)
    target = xmb_folders[xmb_folder_count-1].pitch + XmbFileParent - (XmbFileText-XmbRootText);
  if (xmb_show_options())
    target = xmb_game_popup() ? XmbGameText : XmbRootText;
  if (depth != xmb_depth) {
    xmb_folder_exit = 0;
    xmb_slide_dir = depth > xmb_depth ? 1 : -1;
    if (xmb_slide_dir < 0) {
      xmb_previous = xmb_column;
    } else {
      xmb_previous = xmb_parent;
      xmb_origins[depth] = xmb_world_x(xmb_depth) + xmb_column_pitch();
    }
  }
  if (depth != xmb_depth || target != xmb_target_x) {
    // L/R 在详情和设置间切换时，层级相同，内容宽度不同。
    if (depth == xmb_depth) xmb_slide_dir = 0;
    xmb_target_x = target;
    xmb_camera_from = xmb_camera;
    xmb_camera_goal = xmb_world_x(depth)-target;
    xmb_depth = depth;
    xmb_column_frame = 0;
  }
  if (xmb_page_motion.remaining) {
    xmb_camera = xmb_camera_goal;
    xmb_column_frame = XmbColumnFrames;
  }
  if (xmb_column_frame < XmbColumnFrames) {
    // 每次提交画面只推进一步，读盘跨过的 VBlank 不计入卷轴进度。
    ++xmb_column_frame;
    // 二次缓出，最后一像素在末帧到位。反向时从当前画面接续。
    int left = XmbColumnFrames - xmb_column_frame;
    int distance = xmb_camera_goal - xmb_camera_from;
    int scale = XmbColumnFrames * XmbColumnFrames;
    int remaining = ((distance < 0 ? -distance : distance) * left * left + scale - 1) / scale;
    xmb_camera = xmb_camera_goal + (distance < 0 ? remaining : -remaining);
  }
  xmb_column_x = xmb_world_x(depth)-xmb_camera;
  xmb_parent_x = depth ? xmb_world_x(depth-1)-xmb_camera : 0;
  xmb_older_x = depth>=2 ? xmb_world_x(depth-2)-xmb_camera : -SCREEN_WIDTH;
  xmb_exit_x = SCREEN_WIDTH;
  if (xmb_slide_dir < 0 && xmb_camera!=xmb_camera_goal)
    xmb_exit_x = MAX(8, MIN(SCREEN_WIDTH, xmb_world_x(depth+1)-xmb_camera));
  if (xmb_camera == xmb_camera_goal)
    xmb_folder_exit = 0;
  xmb_column.count = 0;
  xmb_parent.count = 0;
}

static void xmb_draw_row(volatile uint8_t *frame, const char *text, int x,
                         unsigned y, int right, bool selected, bool parent) {
  x += xmb_page_x;
  right = MIN(SCREEN_WIDTH,right+xmb_page_x);
  int visible = MAX(MAX(0,xmb_page_x),x);
  if (visible >= right)
    return;
  unsigned ink = menu_theme ? FT_COLOR : selected ? (parent ? 20 : FT_COLOR) : (parent ? 23 : 22);
  // 滑入和滑出的亮度使用同一帧序，长短标题从同一帧开始显现。
  if (!parent && x>XmbPaneText && xmb_column_frame < XmbColumnFrames) {
    unsigned light = (xmb_slide_dir > 0 ? xmb_column_frame : XmbColumnFrames-xmb_column_frame)
                     * 15 / XmbColumnFrames;
    if (!menu_theme)
      ink = (selected ? 224 : 240) + light;
  }
  draw_text_idx8_bus16_range(text, (uint8_t*)frame+y*240+visible, visible-x, right-visible, SCREEN_WIDTH, ink);
}

IWRAM_CODE
static void xmb_cache_text(t_xmb_column *column, const char *text, unsigned y, bool selected) {
  if (column->count < XmbPanelRows) {
    t_xmb_column_row *row = &column->rows[column->count++];
    unsigned len = 0;
    while (len < sizeof(row->text)-1 && text[len]) {
      row->text[len] = text[len];
      ++len;
    }
    while (len && ((unsigned char)text[len] & 0xc0) == 0x80)
      --len;
    row->text[len] = 0;
    row->file = false;
    row->symbol = 0;
    row->y = y;
    row->selected = selected;
  }
}

static void xmb_panel_row(volatile uint8_t *frame, const char *text, unsigned y, bool selected) {
  xmb_cache_text(&xmb_column,text,y,selected);
  if (selected) {
    int end = xmb_column_x+font_width(text)+8;
    xmb_selection(xmb_column_x-8,MIN((int)xmb_exit_x-4,end),y);
  }
  xmb_draw_row(frame, text, xmb_column_x, y, (int)xmb_exit_x-10, selected, false);
}

static __attribute__((noinline)) void xmb_detail_row(volatile uint8_t *frame, const char *text, unsigned y) {
  xmb_cache_text(&xmb_column,text,y,false);
  if (xmb_camera == xmb_camera_goal && xmb_column_x >= 0 && (int)xmb_exit_x > xmb_column_x+8)
    draw_text_ovf_rotate(text, frame, xmb_column_x, y, xmb_exit_x-xmb_column_x, &spop.anim);
  else
    xmb_draw_row(frame,text,xmb_column_x,y,xmb_exit_x,false,false);
}

static void xmb_setting_icon(int x, int y, unsigned symbol) {
  int left = x-22;
  if (symbol && left > -16 && left < SCREEN_WIDTH)
    render_icon(left & 511, y, symbol-1);
}

static void xmb_finish_column(volatile uint8_t *frame) {
  if (xmb_slide_dir > 0 && xmb_depth>=2 && xmb_camera!=xmb_camera_goal) {
    for (unsigned i=0; i<xmb_previous.count; ++i) {
      const t_xmb_column_row *r = &xmb_previous.rows[i];
      int x = xmb_older_x + (r->file ? XmbFileText-XmbRootText : 0);
      xmb_setting_icon(x,r->y,r->symbol);
      xmb_draw_row(frame,r->text,x,r->y,xmb_parent_x-8,r->selected,true);
    }
  }
  if (xmb_exit_x >= SCREEN_WIDTH)
    return;
  int x = xmb_world_x(xmb_depth+1)-xmb_camera;
  for (unsigned i = 0; i < xmb_previous.count; ++i) {
    const t_xmb_column_row *row = &xmb_previous.rows[i];
    xmb_setting_icon(x,row->y,row->symbol);
    xmb_draw_row(frame, row->text, x, row->y, SCREEN_WIDTH, row->selected, false);
  }
}

static void xmb_folder_column(volatile uint8_t *frame, const t_xmb_column *column,
                              int x, int right, bool leaving) {
  if (right <= 0 || x-XmbFileIconGap >= SCREEN_WIDTH) return;
  for (unsigned i=0; i<column->count; ++i) {
    const t_xmb_column_row *row = &column->rows[i];
    int icon_x = x-XmbFileIconGap;
    if (row->symbol && icon_x > -16 && icon_x < SCREEN_WIDTH) {
      if (leaving && xmb_column_frame >= XmbColumnFrames/2)
        render_icon_trans(icon_x & 511,row->y,row->symbol-1);
      else
        render_icon(icon_x & 511,row->y,row->symbol-1);
    }
    xmb_draw_row(frame,row->text,x,row->y,right,row->selected,!leaving);
  }
}

static void xmb_files_view(volatile uint8_t *frame, bool pane) {
  int tab=smenu.menu_tab, count, selected;
  if (tab==MENUTAB_ROMBROWSE) {
    count=smenu.browser.dispentries; selected=smenu.browser.selector;
  } else if (tab==MENUTAB_NORBROWSE) {
    count=smenu.fbrowser.maxentries; selected=smenu.fbrowser.selector;
  } else {
    count=smenu.recent.maxentries; selected=smenu.recent.selector;
  }
  int shift = -xmb_camera;
  int label_x = XmbFileText+shift;
  int right = pane ? xmb_column_x-10 : (int)xmb_exit_x-10;
  if (tab == MENUTAB_ROMBROWSE) {
    int next = label_x;
    for (unsigned i=xmb_folder_count; i && next>36; --i) {
      const t_xmb_column *prev = &xmb_folders[i-1];
      int x = next-prev->pitch;
      xmb_folder_column(frame,prev,x,next-40,false);
      next = x;
    }
    if (xmb_folder_exit) {
      int x = label_x+xmb_folder_exit;
      xmb_folder_column(frame,&xmb_previous,x,SCREEN_WIDTH,true);
      right = MIN(right,x-32);
    }
  }
  if (!count) {
    const char *empty = msgs[lang_id][tab==MENUTAB_NORBROWSE ? MSG_NOR_EMPTY : MSG_BROW_EMPTY];
    xmb_cache_text(&xmb_column,empty,XmbListTop,false);
    xmb_draw_row(frame,empty,label_x,XmbListTop,right,false,false);
    return;
  }
  right = MIN(right,label_x+188);
  int visible_x = MAX(0,label_x+xmb_page_x);
  int width = MAX(0,MIN(SCREEN_WIDTH,right+xmb_page_x) - visible_x);
  bool entering = tab==MENUTAB_ROMBROWSE && !pane && xmb_folder_count &&
                  !xmb_folder_exit && xmb_slide_dir==0 && xmb_column_frame<XmbColumnFrames;
  t_xmb_list list = xmb_list_layout(selected,0,count-1,pane);
  for (int index=list.first; index<=list.last; ++index) {
    int y = xmb_row_y(list,index);
    bool focused = index == selected;
    const char *name;
    unsigned icon;
    if (tab==MENUTAB_ROMBROWSE) {
      const t_centry *e=sdr_state->filefilter[index];
      name=e->fname;
      icon=ishidden(e) ? (e->isdir ? ICON_HFOLDER : ICON_HFILE) :
                        e->isdir ? ICON_FOLDER : guessicon(name);
    } else if (tab==MENUTAB_NORBROWSE) {
      const t_flash_game_entry *e=&sdr_state->nordata.games[index];
      name=e->game_name+e->bnoffset; icon=ICON_GBACART;
    } else {
      const t_rentry *e=&sdr_state->rentries[index];
      name=e->fpath+e->fname_offset; icon=guessicon(name);
    }
    int icon_x = label_x-XmbFileIconGap;
    if (icon_x > -16 && icon_x < SCREEN_WIDTH) {
      if (entering && xmb_column_frame < XmbColumnFrames/2)
        render_icon_trans(icon_x&511,y,icon);
      else
        render_icon(icon_x&511,y,icon);
    }
    if (!pane && focused) {
      int end = label_x+(int)font_width(name);
      xmb_selection(8+shift,MIN(right+6,end+8),y);
    }
    t_xmb_column *column = pane ? &xmb_parent : &xmb_column;
    xmb_cache_text(column,name,y,focused);
    t_xmb_column_row *record = &column->rows[column->count-1];
    record->file = true;
    record->symbol = 1+icon;
    unsigned ink = menu_theme ? FT_COLOR : focused ? (pane ? 20 : FT_COLOR) : (pane ? 23 : 22);
    if (entering && !menu_theme)
      ink = (focused ? 224 : 240) + xmb_column_frame*15/XmbColumnFrames;
    if (focused)
      draw_scrolling_text(name,frame,label_x,y,MAX(0,right-label_x),&smenu.anim_state,ink);
    else if (width)
      draw_text_idx8_bus16_range(name,(uint8_t*)frame+240*y+visible_x,visible_x-label_x-xmb_page_x,width,
                                 SCREEN_WIDTH,ink);
  }
}

static void xmb_files(volatile uint8_t *frame) {
  xmb_files_view(frame, false);
}

static void xmb_parent_row(volatile uint8_t *frame, const char *label, unsigned y, bool selected) {
  xmb_cache_text(&xmb_parent,label,y,selected);
  xmb_draw_row(frame, label, xmb_parent_x, y, xmb_column_x-10, selected, true);
}
