// Orbit 皮肤及共用的设置、子页布局。
typedef struct {
  uint8_t header[20*240], footer[20*240], scenes[4][120][240];
  uint16_t bgpal[192], objpal[64];
  uint8_t icons[17][256];
  char tab_names[2][MENUTAB_MAX][16];
  uint8_t info_logo[7][31], padding[3];
  uint8_t panel[208*108], sky[240*160], ship[4096+256];
  uint16_t dim[4][128];
  uint16_t file_icons[3][12];
  uint8_t stamps[8][120];
  uint16_t drum_colors[32];
  uint8_t faces[2][4][64][16];
} t_orbit_skin;
static const t_orbit_skin *skin;
static char xmb_tab_names[2][MENUTAB_MAX][16] __attribute__((aligned(4)));
static uint32_t xmb_clock_start, xmb_clock_setting;

void xmb_copy_background(volatile void *target, const void *source, unsigned blocks);
static const char *xmb_page_title(void);
static bool xmb_game_popup(void);
static bool xmb_show_options(void);
static bool xmb_picker_open(void);
static bool xmb_reuse_options;
static unsigned xmb_saved_rows;
static int xmb_active_y;

static void orbit_clock(volatile uint8_t *frame) {
  if (xmb_clock_setting!=rtcvalue_default) {
    xmb_clock_start=frame_count;
    xmb_clock_setting=rtcvalue_default;
  }
  uint32_t elapsed=frame_count-xmb_clock_start;
  t_dec_date date;
  timestamp2date(rtcvalue_default+(uint32_t)(((uint64_t)elapsed*280896)>>24), &date);
  char time[6]={'0'+date.hour/10,'0'+date.hour%10,':','0'+date.min/10,'0'+date.min%10,0};
  draw_text_idx8_bus16(time,(uint8_t*)frame+240*2+196,240,21);
}

enum {
  OrbitLeft = 12, OrbitRight = 228, OrbitInner = 222,
  XmbRootText = 48, XmbGameText = 26, XmbRowTop = 50, XmbRowStep = 18,
  XmbPanelRows = 5, XmbListTop = 46, XmbListBottom = 118
};
static int xmb_column_x;
static unsigned xmb_option_slot;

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
  xmb_goal = (t_xmb_focus){MAX(OrbitLeft+4,left),MIN(OrbitRight-4,right),y};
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
  if (y != xmb_active_y && (xmb_picker.phase != XmbChoiceFrames ||
      left < OrbitInner-xmb_picker.width || y < xmb_picker.top+1 ||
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

// 弹窗子页共享同一块内容区，页面切换只平移内部的文字与图标。
static void orbit_layout(void) {
  xmb_scroll.tick = frame_count - xmb_scroll.started;
  xmb_column_x = xmb_game_popup() ? XmbGameText : XmbRootText;
  xmb_option_slot = 0;
}

static void xmb_draw_row(volatile uint8_t *frame, const char *text, int x,
                         unsigned y, int right, bool selected, bool parent) {
  x += xmb_page_x;
  right = MIN(OrbitInner,right+xmb_page_x);
  int visible = MAX(MAX(OrbitLeft+6,xmb_page_x),x);
  if (visible >= right)
    return;
  unsigned ink = menu_theme ? FT_COLOR : selected ? (parent ? 20 : FT_COLOR) : (parent ? 23 : 22);
  draw_text_idx8_bus16_range(text, (uint8_t*)frame+y*240+visible, visible-x, right-visible, SCREEN_WIDTH, ink);
}

static void xmb_detail_row(volatile uint8_t *frame, const char *text, unsigned y) {
  if (!xmb_page_x)
    draw_text_ovf_rotate(text,frame,XmbGameText,y,OrbitInner-XmbGameText,&spop.anim);
  else
    xmb_draw_row(frame,text,XmbGameText,y,OrbitInner,false,false);
}

extern void xmb_blit_columns(uint8_t *, const uint16_t *, unsigned, unsigned, unsigned);

// 系统列表用整行底色指示位置，亮色只落在可操作的数值或候选项上。
enum { OrbitAccent = 20, OrbitInk = 29, OrbitBand = 31, OrbitMuted = 23 };

static void orbit_row_band(volatile uint8_t *frame, int y, int left, int right) {
  if (xmb_page_x) return;
  for (int i=-1; i<=16; ++i) {
    volatile uint8_t *line = frame+(y+i)*240+left;
    dma_memset16(line,dup8(menu_theme ? HI_COLOR : OrbitBand),(right-left)/2);
    if (i>=1 && i<15) *(volatile uint16_t *)line = dup8(OrbitAccent);
  }
}

static void orbit_arrow(volatile uint8_t *frame, int x, int y, bool forward) {
  static const uint16_t arrows[][4] = {{8,28,62,127},{127,62,28,8}};
  xmb_blit_columns((uint8_t *)frame+(y+4)*240+x,arrows[forward],4,OrbitInk,240);
}

static void orbit_field(volatile uint8_t *frame, int left, int right, int y) {
  left &= ~1;
  for (int i=0; i<18; ++i) {
    int x = left + (i<2 ? 4-2*i : 0);
    int end = right - (i>=16 ? 2*(i-15) : 0);
    dma_memset16(frame+(y-1+i)*240+x,dup8(OrbitAccent),(end-x)/2);
  }
}

static void xmb_setting_icon(int x, int y, unsigned symbol) {
  int left = x-22;
  if (symbol && left > -16 && left < SCREEN_WIDTH)
    render_icon(left & 511, y, symbol-1);
}
