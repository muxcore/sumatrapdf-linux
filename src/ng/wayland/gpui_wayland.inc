// Native Wayland backend for gpui on Linux (Omarchy / Hyprland).
// Included inside `namespace gpui` from ext/gpui/gpui.cpp when GPUI_USE_WAYLAND is defined.

struct WlShmBuf {
    wl_buffer* buf = nullptr;
    cairo_surface_t* cairo = nullptr;
    void* data = nullptr;
    size_t size = 0;
    int w = 0;
    int h = 0;
    bool busy = false;
};

struct WlOutputInfo {
    uint32_t name = 0;
    wl_output* output = nullptr;
    int x = 0;
    int y = 0;
    int w = 1920;
    int h = 1080;
    int scale = 1;
    int refreshMHz = 60000;
};

struct PlatWindow {
    wl_surface* surface = nullptr;
    xdg_surface* xdgSurface = nullptr;
    xdg_toplevel* xdgToplevel = nullptr;
    xdg_popup* xdgPopup = nullptr;
    xdg_positioner* xdgPositioner = nullptr;
    zxdg_toplevel_decoration_v1* decoration = nullptr;
    wl_callback* frameCb = nullptr;

    WlShmBuf bufs[3] = {};
    int lastPresented = -1;

    bool configured = false;
    bool waitFrame = false;
    bool visible = false;
    bool closed = false;
    bool serverDecorated = false;

    bool accessibilityFocused = false;
    Str accessibilityTitle = {};

    int dipW = 800;
    int dipH = 600;
    int pxW = 800;
    int pxH = 600;
    int scale = 1;
    int pendingW = 0;
    int pendingH = 0;
    bool pendingMax = false;
    bool pendingFull = false;
    bool pendingActive = false;
    Tiling pendingTiling = {};

    double nextTick = 0;
    double nextFrame = 0;
    double framePeriod = 1.0 / 60.0;

    int edge = -1;
    CursorKind edgeUnder = CursorKind::Arrow;
    WindowButtonSupport buttonSupport = {};

    ScreenBounds lastFrame = {};
};

static wl_display* gWlDisplay = nullptr;
static wl_registry* gWlRegistry = nullptr;
static wl_compositor* gWlCompositor = nullptr;
static wl_shm* gWlShm = nullptr;
static xdg_wm_base* gXdgWmBase = nullptr;
static zxdg_decoration_manager_v1* gXdgDecoMgr = nullptr;
static wl_seat* gWlSeat = nullptr;
static wl_pointer* gWlPointer = nullptr;
static wl_keyboard* gWlKeyboard = nullptr;
static wl_data_device_manager* gWlDataMgr = nullptr;
static wl_data_device* gWlDataDevice = nullptr;
static wp_cursor_shape_manager_v1* gCursorShapeMgr = nullptr;
static wp_cursor_shape_device_v1* gCursorShapeDev = nullptr;

static wl_cursor_theme* gCursorTheme = nullptr;
static wl_surface* gCursorSurface = nullptr;

static xkb_context* gXkbCtx = nullptr;
static xkb_keymap* gXkbKeymap = nullptr;
static xkb_state* gXkbState = nullptr;

static App* gWlApp = nullptr;
static Vec<WlOutputInfo> gOutputs;

static Window* gPointerWin = nullptr;
static Window* gKeyboardWin = nullptr;
static float gPointerX = 0.f;
static float gPointerY = 0.f;
static uint32_t gPointerButtons = 0;
static uint32_t gLastPointerSerial = 0;
static uint32_t gLastSerial = 0;

static bool gModShift = false;
static bool gModCtrl = false;
static bool gModAlt = false;
static bool gModSuper = false;

static int32_t gRepeatRate = 25;
static int32_t gRepeatDelayMs = 400;
static uint32_t gRepeatKey = 0;
static double gRepeatNextTime = 0;

static float gScrollAccumX = 0.f;
static float gScrollAccumY = 0.f;
static bool gScrollPending = false;

static Str gClipboard = {};
static Str gClipboardPng = {};
static Str gClipboardPaths = {};
static bool gClipboardCut = false;
static wl_data_source* gClipboardSource = nullptr;
static wl_data_offer* gSelectionOffer = nullptr;
static Vec<Str> gSelectionMimes;

static wl_data_offer* gDndOffer = nullptr;
static Window* gDndWin = nullptr;
static bool gDndHasUri = false;
static float gDndX = 0.f;
static float gDndY = 0.f;

static WindowButtonLayout gButtonLayout = {
    true,
    {},
    {WindowButton::Minimize, WindowButton::Maximize, WindowButton::Close},
};

static int gWakeFd[2] = {-1, -1};
static PlatLoopPrepare gLoopPrepare = nullptr;
static PlatLoopDispatch gLoopDispatch = nullptr;

double TimeNow() {
    struct timespec ts = {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void WakeInit() {
    if (gWakeFd[0] >= 0) return;
    if (pipe(gWakeFd) != 0) {
        gWakeFd[0] = -1;
        gWakeFd[1] = -1;
        return;
    }
    fcntl(gWakeFd[0], F_SETFL, O_NONBLOCK);
    fcntl(gWakeFd[1], F_SETFL, O_NONBLOCK);
}

static void WakeShutdown() {
    for (int i = 0; i < 2; i++) {
        if (gWakeFd[i] >= 0) {
            close(gWakeFd[i]);
            gWakeFd[i] = -1;
        }
    }
}

static void WakeConsume() {
    if (gWakeFd[0] < 0) return;
    char buf[64];
    while (read(gWakeFd[0], buf, sizeof(buf)) > 0) {
    }
}

void PlatWake(App* app) {
    (void)app;
    if (gWakeFd[1] < 0) return;
    char b = 1;
    ssize_t n = write(gWakeFd[1], &b, 1);
    (void)n;
}

void PlatAddLoopSource(PlatLoopPrepare prepare, PlatLoopDispatch dispatch) {
    if (gLoopPrepare && gLoopPrepare != prepare) {
        logf("PlatAddLoopSource: a second loop source is not supported\n");
        return;
    }
    gLoopPrepare = prepare;
    gLoopDispatch = dispatch;
}

static Window* FindWlWindow(wl_surface* surf) {
    if (!gWlApp || !surf) return nullptr;
    for (Window* w : gWlApp->windows) {
        if (w && w->plat && w->plat->surface == surf) return w;
    }
    return nullptr;
}

static Modifiers CurrentMods() {
    Modifiers m;
    m.control = gModCtrl;
    m.alt = gModAlt;
    m.shift = gModShift;
    m.platform = gModSuper;
    return m;
}

static int KeyFor(xkb_keysym_t ks) {
    switch (ks) {
        case XKB_KEY_BackSpace: return KeyBack;
        case XKB_KEY_Tab:
        case XKB_KEY_ISO_Left_Tab: return KeyTab;
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter: return KeyReturn;
        case XKB_KEY_Shift_L:
        case XKB_KEY_Shift_R: return KeyShift;
        case XKB_KEY_Control_L:
        case XKB_KEY_Control_R: return KeyControl;
        case XKB_KEY_Alt_L:
        case XKB_KEY_Alt_R: return KeyAlt;
        case XKB_KEY_Escape: return KeyEscape;
        case XKB_KEY_space: return KeySpace;
        case XKB_KEY_Prior:
        case XKB_KEY_KP_Prior: return KeyPageUp;
        case XKB_KEY_Next:
        case XKB_KEY_KP_Next: return KeyPageDown;
        case XKB_KEY_End:
        case XKB_KEY_KP_End: return KeyEnd;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home: return KeyHome;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left: return KeyLeft;
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up: return KeyUp;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right: return KeyRight;
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down: return KeyDown;
        case XKB_KEY_Insert:
        case XKB_KEY_KP_Insert: return KeyInsert;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete: return KeyDelete;
        case XKB_KEY_Menu: return KeyApps;
        case XKB_KEY_XF86Back: return KeyBrowserBack;
        case XKB_KEY_XF86Forward: return KeyBrowserForward;
        case XKB_KEY_XF86AudioMute: return KeyVolumeMute;
        case XKB_KEY_XF86AudioLowerVolume: return KeyVolumeDown;
        case XKB_KEY_XF86AudioRaiseVolume: return KeyVolumeUp;
        case XKB_KEY_XF86AudioNext: return KeyMediaNextTrack;
        case XKB_KEY_XF86AudioPrev: return KeyMediaPrevTrack;
        case XKB_KEY_XF86AudioStop: return KeyMediaStop;
        case XKB_KEY_XF86AudioPlay:
        case XKB_KEY_XF86AudioPause: return KeyMediaPlayPause;
        case XKB_KEY_XF86Cut: return KeyCut;
        case XKB_KEY_XF86Copy: return KeyCopy;
        case XKB_KEY_XF86Paste: return KeyPaste;
        case XKB_KEY_XF86New: return KeyNew;
        case XKB_KEY_XF86Open: return KeyOpen;
        case XKB_KEY_XF86Save: return KeySave;
        case XKB_KEY_minus:
        case XKB_KEY_underscore: return KeyMinus;
        case XKB_KEY_equal:
        case XKB_KEY_plus: return KeyEqual;
        case XKB_KEY_bracketleft:
        case XKB_KEY_braceleft: return KeyLeftBracket;
        case XKB_KEY_bracketright:
        case XKB_KEY_braceright: return KeyRightBracket;
        case XKB_KEY_backslash:
        case XKB_KEY_bar: return KeyBackslash;
        case XKB_KEY_semicolon:
        case XKB_KEY_colon: return KeySemicolon;
        case XKB_KEY_apostrophe:
        case XKB_KEY_quotedbl: return KeyQuote;
        case XKB_KEY_comma:
        case XKB_KEY_less: return KeyComma;
        case XKB_KEY_period:
        case XKB_KEY_greater: return KeyPeriod;
        case XKB_KEY_slash:
        case XKB_KEY_question: return KeySlash;
        case XKB_KEY_grave:
        case XKB_KEY_asciitilde: return KeyBacktick;
        case XKB_KEY_exclam: return '1';
        case XKB_KEY_at: return '2';
        case XKB_KEY_numbersign: return '3';
        case XKB_KEY_dollar: return '4';
        case XKB_KEY_percent: return '5';
        case XKB_KEY_asciicircum: return '6';
        case XKB_KEY_ampersand: return '7';
        case XKB_KEY_asterisk: return '8';
        case XKB_KEY_parenleft: return '9';
        case XKB_KEY_parenright: return '0';
        case XKB_KEY_KP_Add: return KeyKpAdd;
        case XKB_KEY_KP_Subtract: return KeyKpSubtract;
        case XKB_KEY_KP_Multiply: return KeyKpMultiply;
        case XKB_KEY_KP_Divide: return KeyKpDivide;
        case XKB_KEY_KP_Decimal: return KeyKpDecimal;
        case XKB_KEY_KP_Separator: return KeyKpSeparator;
        case XKB_KEY_KP_Equal: return KeyKpEqual;
        case XKB_KEY_KP_Begin: return KeyKpBegin;
        case XKB_KEY_KP_Space: return KeySpace;
        case XKB_KEY_KP_Tab: return KeyTab;
        default: break;
    }
    if (ks >= XKB_KEY_F1 && ks <= XKB_KEY_F24) return KeyF1 + (int)(ks - XKB_KEY_F1);
    if (ks >= XKB_KEY_F25 && ks <= XKB_KEY_F35) return KeyF25 + (int)(ks - XKB_KEY_F25);
    if (ks >= XKB_KEY_KP_F1 && ks <= XKB_KEY_KP_F4) return KeyF1 + (int)(ks - XKB_KEY_KP_F1);
    if (ks >= XKB_KEY_KP_0 && ks <= XKB_KEY_KP_9) return KeyNumpad0 + (int)(ks - XKB_KEY_KP_0);
    if (ks >= XKB_KEY_a && ks <= XKB_KEY_z) return (int)(ks - XKB_KEY_a) + 'A';
    if (ks >= XKB_KEY_A && ks <= XKB_KEY_Z) return (int)(ks - XKB_KEY_A) + 'A';
    if (ks >= XKB_KEY_0 && ks <= XKB_KEY_9) return (int)(ks - XKB_KEY_0) + '0';
    return 0;
}

// ─── SHM buffers & rendering ─────────────────────────────────────────────

static void DestroyShmBuf(WlShmBuf& b) {
    if (b.cairo) {
        cairo_surface_destroy(b.cairo);
        b.cairo = nullptr;
    }
    if (b.buf) {
        wl_buffer_destroy(b.buf);
        b.buf = nullptr;
    }
    if (b.data && b.size > 0) {
        munmap(b.data, b.size);
        b.data = nullptr;
    }
    b.size = 0;
    b.w = 0;
    b.h = 0;
    b.busy = false;
}

static void OnBufferRelease(void* data, wl_buffer* buffer) {
    (void)buffer;
    auto* b = (WlShmBuf*)data;
    b->busy = false;
}

static const wl_buffer_listener kBufferListener = {
    .release = OnBufferRelease,
};

static WlShmBuf* AcquireShmBuf(PlatWindow* pw, int w, int h) {
    if (!gWlShm || w <= 0 || h <= 0) return nullptr;
    int idx = -1;
    for (int i = 0; i < 3; i++) {
        if (!pw->bufs[i].busy) {
            idx = i;
            break;
        }
    }
    if (idx < 0) idx = 0;
    WlShmBuf& b = pw->bufs[idx];
    if (b.buf && b.w == w && b.h == h && !b.busy) {
        pw->lastPresented = idx;
        return &b;
    }
    DestroyShmBuf(b);

    int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, w);
    size_t size = (size_t)stride * (size_t)h;
    int fd = memfd_create("gpui-wl-shm", MFD_CLOEXEC);
    if (fd < 0) return nullptr;
    if (ftruncate(fd, (off_t)size) != 0) {
        close(fd);
        return nullptr;
    }
    void* data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        close(fd);
        return nullptr;
    }
    wl_shm_pool* pool = wl_shm_create_pool(gWlShm, fd, (int32_t)size);
    close(fd);
    if (!pool) {
        munmap(data, size);
        return nullptr;
    }
    wl_buffer* buf = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    if (!buf) {
        munmap(data, size);
        return nullptr;
    }
    wl_buffer_add_listener(buf, &kBufferListener, &b);
    cairo_surface_t* cairo = cairo_image_surface_create_for_data(
        (unsigned char*)data, CAIRO_FORMAT_ARGB32, w, h, stride);
    b.buf = buf;
    b.cairo = cairo;
    b.data = data;
    b.size = size;
    b.w = w;
    b.h = h;
    b.busy = false;
    pw->lastPresented = idx;
    return &b;
}

static void OnFrameDone(void* data, wl_callback* cb, uint32_t time) {
    (void)time;
    wl_callback_destroy(cb);
    auto* win = (Window*)data;
    if (win && win->plat && win->plat->frameCb == cb) {
        win->plat->frameCb = nullptr;
        win->plat->waitFrame = false;
    }
}

static const wl_callback_listener kFrameListener = {
    .done = OnFrameDone,
};

static void Redraw(Window* win) {
    PlatWindow* pw = win->plat;
    if (!pw || !pw->surface || !pw->configured || !pw->visible) return;
    if (pw->pxW <= 0 || pw->pxH <= 0) return;
    win->dirty = false;

    WlShmBuf* b = AcquireShmBuf(pw, pw->pxW, pw->pxH);
    if (!b || !b->cairo) return;

    win->paint.dpi = 96 * pw->scale;
    cairo_surface_set_device_scale(b->cairo, (double)pw->scale, (double)pw->scale);
    WindowDrawFrame(win, b->cairo, pw->pxW, pw->pxH, (float)pw->dipW, (float)pw->dipH);
    cairo_surface_flush(b->cairo);

    wl_surface_set_buffer_scale(pw->surface, pw->scale);
    wl_surface_attach(pw->surface, b->buf, 0, 0);
    wl_surface_damage_buffer(pw->surface, 0, 0, pw->pxW, pw->pxH);
    b->busy = true;

    if (!pw->frameCb) {
        pw->frameCb = wl_surface_frame(pw->surface);
        if (pw->frameCb) {
            wl_callback_add_listener(pw->frameCb, &kFrameListener, win);
        }
    }
    wl_surface_commit(pw->surface);
    wl_display_flush(gWlDisplay);
}

// ─── Cursors ─────────────────────────────────────────────────────────────

static enum wp_cursor_shape_device_v1_shape CursorShapeFor(CursorKind kind) {
    switch (kind) {
        case CursorKind::Arrow: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
        case CursorKind::IBeam: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
        case CursorKind::Pointer: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
        case CursorKind::ResizeLeftRight: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
        case CursorKind::ResizeUpDown: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
        case CursorKind::Crosshair: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR;
        case CursorKind::OpenHand: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRAB;
        case CursorKind::ClosedHand: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRABBING;
        case CursorKind::ResizeLeft: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE;
        case CursorKind::ResizeRight: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE;
        case CursorKind::ColResize: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COL_RESIZE;
        case CursorKind::ResizeUp: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE;
        case CursorKind::ResizeDown: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE;
        case CursorKind::RowResize: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ROW_RESIZE;
        case CursorKind::ResizeUpLeftDownRight: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE;
        case CursorKind::ResizeUpRightDownLeft: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE;
        case CursorKind::IBeamVertical: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_VERTICAL_TEXT;
        case CursorKind::NotAllowed: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED;
        case CursorKind::DragLink: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALIAS;
        case CursorKind::DragCopy: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COPY;
        case CursorKind::ContextMenu: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CONTEXT_MENU;
        default: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
    }
}

static const char* CursorNameFor(CursorKind kind) {
    switch (kind) {
        case CursorKind::Arrow: return "left_ptr";
        case CursorKind::IBeam: return "xterm";
        case CursorKind::Pointer: return "hand2";
        case CursorKind::ResizeLeftRight: return "sb_h_double_arrow";
        case CursorKind::ResizeUpDown: return "sb_v_double_arrow";
        case CursorKind::Crosshair: return "crosshair";
        case CursorKind::OpenHand: return "grab";
        case CursorKind::ClosedHand: return "grabbing";
        case CursorKind::ResizeLeft: return "left_side";
        case CursorKind::ResizeRight: return "right_side";
        case CursorKind::ColResize: return "sb_h_double_arrow";
        case CursorKind::ResizeUp: return "top_side";
        case CursorKind::ResizeDown: return "bottom_side";
        case CursorKind::RowResize: return "sb_v_double_arrow";
        case CursorKind::ResizeUpLeftDownRight: return "top_left_corner";
        case CursorKind::ResizeUpRightDownLeft: return "top_right_corner";
        case CursorKind::IBeamVertical: return "xterm";
        case CursorKind::NotAllowed: return "not-allowed";
        case CursorKind::DragLink: return "alias";
        case CursorKind::DragCopy: return "copy";
        case CursorKind::ContextMenu: return "context-menu";
        default: return "left_ptr";
    }
}

void PlatSetCursor(Window* win, CursorKind kind) {
    if (!gWlPointer || win != gPointerWin || !gLastPointerSerial) return;
    if (win && win->cursorHidden) {
        wl_pointer_set_cursor(gWlPointer, gLastPointerSerial, nullptr, 0, 0);
        return;
    }
    if (gCursorShapeDev) {
        wp_cursor_shape_device_v1_set_shape(gCursorShapeDev, gLastPointerSerial, CursorShapeFor(kind));
        return;
    }
    if (!gCursorTheme && gWlShm) {
        gCursorTheme = wl_cursor_theme_load(nullptr, 24, gWlShm);
    }
    if (!gCursorSurface && gWlCompositor) {
        gCursorSurface = wl_compositor_create_surface(gWlCompositor);
    }
    if (gCursorTheme && gCursorSurface) {
        wl_cursor* cur = wl_cursor_theme_get_cursor(gCursorTheme, CursorNameFor(kind));
        if (!cur) cur = wl_cursor_theme_get_cursor(gCursorTheme, "left_ptr");
        if (cur && cur->image_count > 0) {
            wl_cursor_image* img = cur->images[0];
            wl_buffer* buf = wl_cursor_image_get_buffer(img);
            wl_pointer_set_cursor(gWlPointer, gLastPointerSerial, gCursorSurface,
                                  (int32_t)img->hotspot_x, (int32_t)img->hotspot_y);
            wl_surface_attach(gCursorSurface, buf, 0, 0);
            wl_surface_damage_buffer(gCursorSurface, 0, 0, (int32_t)img->width, (int32_t)img->height);
            wl_surface_commit(gCursorSurface);
        }
    }
}

// ─── Client-side window chrome helpers ───────────────────────────────────

static bool ClientDecorated(Window* win) {
    if (!win || !win->plat) return false;
    if (win->opts.clientTitleBar || win->opts.borderless) return true;
    return !win->plat->serverDecorated;
}

static uint32_t XdgEdgeFromDir(int dir) {
    switch (dir) {
        case 0: return XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT;
        case 1: return XDG_TOPLEVEL_RESIZE_EDGE_TOP;
        case 2: return XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT;
        case 3: return XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
        case 4: return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
        case 5: return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
        case 6: return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
        case 7: return XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
        default: return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
    }
}

static int ResizeEdge(Window* win, float x, float y) {
    PlatWindow* pw = win->plat;
    if (!pw || win->maximized ||
        !WindowBorderOffersResize(ClientDecorated(win), win->opts.resizable, win->tiling)) {
        return -1;
    }
    Tiling tiling = win->tiling;
    float inset = win->clientInset >= 0 ? win->clientInset : 0;
    Edges insets = WindowBorderInsets(inset, tiling);
    return (int)WindowResizeEdge(x, y, (float)pw->dipW, (float)pw->dipH, insets, tiling,
                                 win->resizeHitSize);
}

static void SetEdgeCursor(Window* win, int dir) {
    PlatWindow* pw = win->plat;
    if (!pw || (pw->edge == dir && pw->edgeUnder == win->cursor)) return;
    pw->edge = dir;
    pw->edgeUnder = win->cursor;
    if (dir < 0) {
        PlatSetCursor(win, win->cursor);
        return;
    }
    static const CursorKind kEdgeCursors[8] = {
        CursorKind::ResizeUpLeftDownRight,
        CursorKind::ResizeUp,
        CursorKind::ResizeUpRightDownLeft,
        CursorKind::ResizeRight,
        CursorKind::ResizeUpLeftDownRight,
        CursorKind::ResizeDown,
        CursorKind::ResizeUpRightDownLeft,
        CursorKind::ResizeLeft,
    };
    PlatSetCursor(win, kEdgeCursors[dir]);
}

// ─── XDG Shell & Decoration listeners ────────────────────────────────────

static void OnXdgPing(void* data, xdg_wm_base* wm, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(wm, serial);
}

static const xdg_wm_base_listener kXdgWmBaseListener = {
    .ping = OnXdgPing,
};

static void FrameConfigured(Window* win) {
    PlatWindow* pw = win->plat;
    ScreenBounds now = WindowFrameBounds(win);
    if (now.IsEmpty() || now == pw->lastFrame) return;
    pw->lastFrame = now;
    WindowBoundsNotify(win, WindowBoundsEvent::Changed);
}

static void DestroyPlatWindow(Window* win) {
    if (!win || !win->plat) return;
    PlatWindow* pw = win->plat;
    WindowModalRelease(win);
    pw->accessibilityFocused = false;
    AccessibilityLinuxFocusChanged(win);
    AccessibilityLinuxForgetWindow(win);
    if (gPointerWin == win) gPointerWin = nullptr;
    if (gKeyboardWin == win) {
        gKeyboardWin = nullptr;
        gRepeatKey = 0;
    }
    if (gDndWin == win) gDndWin = nullptr;
    if (pw->frameCb) {
        wl_callback_destroy(pw->frameCb);
        pw->frameCb = nullptr;
    }
    for (int i = 0; i < 3; i++) {
        DestroyShmBuf(pw->bufs[i]);
    }
    if (pw->decoration) {
        zxdg_toplevel_decoration_v1_destroy(pw->decoration);
        pw->decoration = nullptr;
    }
    if (pw->xdgToplevel) {
        xdg_toplevel_destroy(pw->xdgToplevel);
        pw->xdgToplevel = nullptr;
    }
    if (pw->xdgPopup) {
        xdg_popup_destroy(pw->xdgPopup);
        pw->xdgPopup = nullptr;
    }
    if (pw->xdgPositioner) {
        xdg_positioner_destroy(pw->xdgPositioner);
        pw->xdgPositioner = nullptr;
    }
    if (pw->xdgSurface) {
        xdg_surface_destroy(pw->xdgSurface);
        pw->xdgSurface = nullptr;
    }
    if (pw->surface) {
        wl_surface_destroy(pw->surface);
        pw->surface = nullptr;
    }
    if (gWlDisplay) {
        wl_display_flush(gWlDisplay);
    }
    WindowClosed(win);
    StrFree(pw->accessibilityTitle);
    delete pw;
}

static void OnXdgSurfaceConfigure(void* data, xdg_surface* xs, uint32_t serial) {
    auto* win = (Window*)data;
    xdg_surface_ack_configure(xs, serial);
    if (!win || !win->plat) return;
    PlatWindow* pw = win->plat;
    pw->configured = true;

    bool sizeChanged = false;
    if (pw->pendingW > 0 && pw->pendingH > 0) {
        if (pw->dipW != pw->pendingW || pw->dipH != pw->pendingH) {
            pw->dipW = pw->pendingW;
            pw->dipH = pw->pendingH;
            pw->pxW = pw->dipW * pw->scale;
            pw->pxH = pw->dipH * pw->scale;
            sizeChanged = true;
        }
        pw->pendingW = 0;
        pw->pendingH = 0;
    }
    bool wasMax = win->maximized;
    bool wasFull = win->fullScreen;
    win->maximized = pw->pendingMax;
    win->fullScreen = pw->pendingFull;
    win->tiling = pw->pendingTiling;
    if (win->maximized != wasMax || win->fullScreen != wasFull || sizeChanged) {
        FrameConfigured(win);
    }
    WindowSetActive(win, pw->pendingActive);
    win->dirty = true;
}

static const xdg_surface_listener kXdgSurfaceListener = {
    .configure = OnXdgSurfaceConfigure,
};

static void OnXdgToplevelConfigure(void* data, xdg_toplevel* tl, int32_t width, int32_t height,
                                   wl_array* states) {
    (void)tl;
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    PlatWindow* pw = win->plat;
    pw->pendingW = width;
    pw->pendingH = height;
    pw->pendingMax = false;
    pw->pendingFull = false;
    pw->pendingActive = false;
    pw->pendingTiling = {};

    for (uint32_t* s = (uint32_t*)states->data;
         (const char*)s < (const char*)states->data + states->size; s++) {
        switch (*s) {
            case XDG_TOPLEVEL_STATE_MAXIMIZED: pw->pendingMax = true; break;
            case XDG_TOPLEVEL_STATE_FULLSCREEN: pw->pendingFull = true; break;
            case XDG_TOPLEVEL_STATE_ACTIVATED: pw->pendingActive = true; break;
            case XDG_TOPLEVEL_STATE_TILED_LEFT: pw->pendingTiling.left = true; break;
            case XDG_TOPLEVEL_STATE_TILED_RIGHT: pw->pendingTiling.right = true; break;
            case XDG_TOPLEVEL_STATE_TILED_TOP: pw->pendingTiling.top = true; break;
            case XDG_TOPLEVEL_STATE_TILED_BOTTOM: pw->pendingTiling.bottom = true; break;
            default: break;
        }
    }
}

static void OnXdgToplevelClose(void* data, xdg_toplevel* tl) {
    (void)tl;
    auto* win = (Window*)data;
    if (win) {
        AppClose(win);
    }
}

static void OnXdgToplevelConfigureBounds(void* data, xdg_toplevel* tl, int32_t w, int32_t h) {
    (void)data;
    (void)tl;
    (void)w;
    (void)h;
}

static void OnXdgToplevelWmCapabilities(void* data, xdg_toplevel* tl, wl_array* caps) {
    (void)tl;
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    WindowButtonSupport sup = {};
    sup.minimize = false;
    sup.maximize = false;
    for (uint32_t* c = (uint32_t*)caps->data;
         (const char*)c < (const char*)caps->data + caps->size; c++) {
        if (*c == XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE) sup.minimize = true;
        if (*c == XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE) sup.maximize = true;
    }
    win->plat->buttonSupport = sup;
}

static const xdg_toplevel_listener kXdgToplevelListener = {
    .configure = OnXdgToplevelConfigure,
    .close = OnXdgToplevelClose,
    .configure_bounds = OnXdgToplevelConfigureBounds,
    .wm_capabilities = OnXdgToplevelWmCapabilities,
};

static void OnXdgPopupConfigure(void* data, xdg_popup* popup, int32_t x, int32_t y,
                                 int32_t width, int32_t height) {
    (void)popup;
    (void)x;
    (void)y;
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    win->plat->pendingW = width;
    win->plat->pendingH = height;
}

static void OnXdgPopupDone(void* data, xdg_popup* popup) {
    (void)popup;
    auto* win = (Window*)data;
    if (win) DestroyPlatWindow(win);
}

static const xdg_popup_listener kXdgPopupListener = {
    .configure = OnXdgPopupConfigure,
    .popup_done = OnXdgPopupDone,
};

static void OnDecoConfigure(void* data, zxdg_toplevel_decoration_v1* deco, uint32_t mode) {
    (void)deco;
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    win->plat->serverDecorated = (mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    win->dirty = true;
}

static const zxdg_toplevel_decoration_v1_listener kDecoListener = {
    .configure = OnDecoConfigure,
};

// ─── Surface scale ───────────────────────────────────────────────────────

static void OnSurfaceEnter(void* data, wl_surface* surf, wl_output* out) {
    (void)surf;
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    for (int i = 0; i < len(gOutputs); i++) {
        if (gOutputs[i].output == out) {
            int s = gOutputs[i].scale > 0 ? gOutputs[i].scale : 1;
            if (win->plat->scale != s) {
                win->plat->scale = s;
                win->plat->pxW = win->plat->dipW * s;
                win->plat->pxH = win->plat->dipH * s;
                win->dirty = true;
            }
            if (gOutputs[i].refreshMHz > 0) {
                win->plat->framePeriod = 1000.0 / (double)gOutputs[i].refreshMHz;
            }
            break;
        }
    }
}

static void OnSurfaceLeave(void* data, wl_surface* surf, wl_output* out) {
    (void)data;
    (void)surf;
    (void)out;
}

static const wl_surface_listener kSurfaceListener = {
    .enter = OnSurfaceEnter,
    .leave = OnSurfaceLeave,
};

// ─── Pointer & Keyboard ──────────────────────────────────────────────────

static void OnPointerEnter(void* data, wl_pointer* ptr, uint32_t serial, wl_surface* surf,
                           wl_fixed_t sx, wl_fixed_t sy) {
    (void)data;
    (void)ptr;
    gLastPointerSerial = serial;
    gLastSerial = serial;
    gPointerWin = FindWlWindow(surf);
    gPointerX = (float)wl_fixed_to_double(sx);
    gPointerY = (float)wl_fixed_to_double(sy);
    if (gPointerWin) {
        PlatSetCursor(gPointerWin, gPointerWin->cursor);
        PlatformInput in = InputMouseMove(gPointerX, gPointerY, gPointerButtons != 0,
                                          MouseButton::Left, CurrentMods());
        WindowDispatchInput(gPointerWin, &in);
    }
}

static void OnPointerLeave(void* data, wl_pointer* ptr, uint32_t serial, wl_surface* surf) {
    (void)data;
    (void)ptr;
    (void)serial;
    Window* win = FindWlWindow(surf);
    if (win) {
        PlatformInput in = InputMouseExited(gPointerX, gPointerY, gPointerButtons != 0,
                                            MouseButton::Left, CurrentMods());
        WindowDispatchInput(win, &in);
        if (win->plat) win->plat->edge = -1;
    }
    if (gPointerWin == win) gPointerWin = nullptr;
}

static void OnPointerMotion(void* data, wl_pointer* ptr, uint32_t time, wl_fixed_t sx,
                            wl_fixed_t sy) {
    (void)data;
    (void)ptr;
    (void)time;
    gPointerX = (float)wl_fixed_to_double(sx);
    gPointerY = (float)wl_fixed_to_double(sy);
    if (!gPointerWin) return;
    MouseButton held = MouseButton::Left;
    if (gPointerButtons & 2) held = MouseButton::Right;
    else if (gPointerButtons & 4) held = MouseButton::Middle;
    PlatformInput in =
        InputMouseMove(gPointerX, gPointerY, gPointerButtons != 0, held, CurrentMods());
    WindowDispatchInput(gPointerWin, &in);
    SetEdgeCursor(gPointerWin, ResizeEdge(gPointerWin, gPointerX, gPointerY));
}

static void OnPointerButton(void* data, wl_pointer* ptr, uint32_t serial, uint32_t time,
                            uint32_t button, uint32_t state) {
    (void)data;
    (void)ptr;
    (void)time;
    gLastPointerSerial = serial;
    gLastSerial = serial;

    MouseButton mb = MouseButton::Left;
    uint32_t mask = 1;
    if (button == BTN_LEFT) {
        mb = MouseButton::Left;
        mask = 1;
    } else if (button == BTN_RIGHT) {
        mb = MouseButton::Right;
        mask = 2;
    } else if (button == BTN_MIDDLE) {
        mb = MouseButton::Middle;
        mask = 4;
    } else if (button == BTN_SIDE) {
        mb = MouseButton::NavigateBack;
        mask = 8;
    } else if (button == BTN_EXTRA) {
        mb = MouseButton::NavigateForward;
        mask = 16;
    } else {
        return;
    }

    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
        gPointerButtons |= mask;
    } else {
        gPointerButtons &= ~mask;
    }

    Window* win = gPointerWin;
    if (!win) return;
    Modifiers mods = CurrentMods();

    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
        if (mb == MouseButton::Right &&
            WindowChromeHit(win, gPointerX, gPointerY) == ClickWinCaption &&
            win->plat && win->plat->xdgToplevel && gWlSeat) {
            xdg_toplevel_show_window_menu(win->plat->xdgToplevel, gWlSeat, serial,
                                          (int32_t)gPointerX, (int32_t)gPointerY);
            return;
        }
        int clicks = WindowClickCount(win, gPointerX, gPointerY, mb);
        if (mb == MouseButton::Left) {
            int edge = ResizeEdge(win, gPointerX, gPointerY);
            if (edge >= 0 && win->plat && win->plat->xdgToplevel && gWlSeat) {
                WindowCancelPointerGesture(win);
                xdg_toplevel_resize(win->plat->xdgToplevel, gWlSeat, serial,
                                    XdgEdgeFromDir(edge));
                return;
            }
            int chrome = WindowChromeHit(win, gPointerX, gPointerY);
            if (chrome == ClickWinMin) {
                AppMinimize(win);
                return;
            }
            if (chrome == ClickWinMax) {
                AppToggleMaximize(win);
                return;
            }
            if (chrome == ClickWinClose) {
                AppClose(win);
                return;
            }
            if (chrome == ClickWinCaption) {
                if (clicks == 2) {
                    AppToggleMaximize(win);
                } else if (win->plat && win->plat->xdgToplevel && gWlSeat) {
                    WindowCancelPointerGesture(win);
                    xdg_toplevel_move(win->plat->xdgToplevel, gWlSeat, serial);
                }
                return;
            }
        }
        PlatformInput in = InputMouseDown(mb, gPointerX, gPointerY, mods, clicks, false);
        WindowDispatchInput(win, &in);
    } else {
        PlatformInput in =
            InputMouseUp(mb, gPointerX, gPointerY, mods, WindowCurrentClickCount(win));
        WindowDispatchInput(win, &in);
    }
}

static void OnPointerAxis(void* data, wl_pointer* ptr, uint32_t time, uint32_t axis,
                          wl_fixed_t value) {
    (void)data;
    (void)ptr;
    (void)time;
    float v = (float)wl_fixed_to_double(value);
    float scale = WheelNotchPixels(gWlApp) / 15.0f;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
        gScrollAccumY -= v * scale;
        gScrollPending = true;
    } else if (axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        gScrollAccumX -= v * scale;
        gScrollPending = true;
    }
}

static void OnPointerFrame(void* data, wl_pointer* ptr) {
    (void)data;
    (void)ptr;
    if (gScrollPending && gPointerWin) {
        PlatformInput in = InputScrollWheel(gPointerX, gPointerY, gScrollAccumX, gScrollAccumY,
                                            false, CurrentMods(), TouchPhase::Moved);
        WindowDispatchInput(gPointerWin, &in);
    }
    gScrollAccumX = 0.f;
    gScrollAccumY = 0.f;
    gScrollPending = false;
}

static void OnPointerAxisSource(void* data, wl_pointer* ptr, uint32_t src) {
    (void)data;
    (void)ptr;
    (void)src;
}
static void OnPointerAxisStop(void* data, wl_pointer* ptr, uint32_t time, uint32_t axis) {
    (void)data;
    (void)ptr;
    (void)time;
    (void)axis;
}
static void OnPointerAxisDiscrete(void* data, wl_pointer* ptr, uint32_t axis, int32_t discrete) {
    (void)data;
    (void)ptr;
    (void)axis;
    (void)discrete;
}

static const wl_pointer_listener kPointerListener = {
    .enter = OnPointerEnter,
    .leave = OnPointerLeave,
    .motion = OnPointerMotion,
    .button = OnPointerButton,
    .axis = OnPointerAxis,
    .frame = OnPointerFrame,
    .axis_source = OnPointerAxisSource,
    .axis_stop = OnPointerAxisStop,
    .axis_discrete = OnPointerAxisDiscrete,
};

static void DispatchWlKey(Window* win, uint32_t keycode, bool down, bool repeat) {
    if (!win || !gXkbState) return;
    xkb_keysym_t ks = xkb_state_key_get_one_sym(gXkbState, keycode + 8);
    int key = KeyFor(ks);
    if (!key && (gModCtrl || gModAlt || gModSuper) && gXkbKeymap) {
        const xkb_keysym_t* syms = nullptr;
        int nsyms = xkb_keymap_key_get_syms_by_level(gXkbKeymap, keycode + 8, 0, 0, &syms);
        if (nsyms > 0 && syms) {
            key = KeyFor(syms[0]);
        }
    }

    if (down) {
        char buf[64] = {};
        int n = xkb_state_key_get_utf8(gXkbState, keycode + 8, buf, sizeof(buf));
        KeyDownFlags flags;
        flags.held = repeat;
        flags.imeInProgress = KeyIsPrintable(key) && n <= 0 && !gModCtrl && !gModAlt && !gModSuper;
        if (key) {
            WindowKeyDown(win, key, gModShift, gModCtrl, gModAlt, gModSuper, false, flags);
        }
        if (key == KeyBack) {
            WindowChar(win, 8, gModCtrl, gModAlt);
            return;
        }
        if (n <= 0 || gModCtrl || gModAlt || key == KeyReturn || key == KeyTab ||
            key == KeyEscape) {
            return;
        }
        int i = 0;
        while (i < n) {
            uint32_t cp = 0;
            int adv = Utf8At(Str(buf, n), i, &cp);
            if (adv <= 0) break;
            i += adv;
            if (cp >= 32 && cp != 127) {
                WindowChar(win, cp, gModCtrl, gModAlt);
            }
        }
    } else {
        if (key) {
            WindowKeyUp(win, key, gModShift, gModCtrl, gModAlt, gModSuper);
        }
    }
}

static void OnKeyboardKeymap(void* data, wl_keyboard* kb, uint32_t format, int32_t fd,
                             uint32_t size) {
    (void)data;
    (void)kb;
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
        close(fd);
        return;
    }
    char* map = (char*)mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return;
    xkb_keymap* km = xkb_keymap_new_from_string(gXkbCtx, map, XKB_KEYMAP_FORMAT_TEXT_V1,
                                                XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    if (!km) return;
    if (gXkbState) xkb_state_unref(gXkbState);
    if (gXkbKeymap) xkb_keymap_unref(gXkbKeymap);
    gXkbKeymap = km;
    gXkbState = xkb_state_new(gXkbKeymap);
}

static void OnKeyboardEnter(void* data, wl_keyboard* kb, uint32_t serial, wl_surface* surf,
                            wl_array* keys) {
    (void)data;
    (void)kb;
    (void)keys;
    gLastSerial = serial;
    gKeyboardWin = FindWlWindow(surf);
    if (gKeyboardWin) {
        if (gKeyboardWin->plat) {
            gKeyboardWin->plat->accessibilityFocused = true;
            AccessibilityLinuxFocusChanged(gKeyboardWin);
        }
        WindowSetActive(gKeyboardWin, true);
    }
}

static void OnKeyboardLeave(void* data, wl_keyboard* kb, uint32_t serial, wl_surface* surf) {
    (void)data;
    (void)kb;
    (void)serial;
    Window* win = FindWlWindow(surf);
    if (win) {
        if (win->plat) {
            win->plat->accessibilityFocused = false;
            AccessibilityLinuxFocusChanged(win);
        }
        WindowSetActive(win, false);
    }
    if (gKeyboardWin == win) {
        gKeyboardWin = nullptr;
        gRepeatKey = 0;
    }
}

static void OnKeyboardKey(void* data, wl_keyboard* kb, uint32_t serial, uint32_t time, uint32_t key,
                          uint32_t state) {
    (void)data;
    (void)kb;
    (void)time;
    gLastSerial = serial;
    if (!gKeyboardWin) return;
    bool down = (state == WL_KEYBOARD_KEY_STATE_PRESSED);
    DispatchWlKey(gKeyboardWin, key, down, false);
    if (down && gXkbKeymap && xkb_keymap_key_repeats(gXkbKeymap, key + 8) && gRepeatRate > 0) {
        gRepeatKey = key;
        gRepeatNextTime = TimeNow() + (double)gRepeatDelayMs / 1000.0;
    } else if (!down && gRepeatKey == key) {
        gRepeatKey = 0;
    }
}

static void OnKeyboardModifiers(void* data, wl_keyboard* kb, uint32_t serial, uint32_t depressed,
                                uint32_t latched, uint32_t locked, uint32_t group) {
    (void)data;
    (void)kb;
    (void)serial;
    if (!gXkbState) return;
    xkb_state_update_mask(gXkbState, depressed, latched, locked, 0, 0, group);
    gModShift = xkb_state_mod_name_is_active(gXkbState, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0;
    gModCtrl = xkb_state_mod_name_is_active(gXkbState, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
    gModAlt = xkb_state_mod_name_is_active(gXkbState, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0;
    gModSuper = xkb_state_mod_name_is_active(gXkbState, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0;
}

static void OnKeyboardRepeatInfo(void* data, wl_keyboard* kb, int32_t rate, int32_t delay) {
    (void)data;
    (void)kb;
    gRepeatRate = rate;
    gRepeatDelayMs = delay;
}

static const wl_keyboard_listener kKeyboardListener = {
    .keymap = OnKeyboardKeymap,
    .enter = OnKeyboardEnter,
    .leave = OnKeyboardLeave,
    .key = OnKeyboardKey,
    .modifiers = OnKeyboardModifiers,
    .repeat_info = OnKeyboardRepeatInfo,
};

// ─── Clipboard & Drag-and-Drop (wl_data_device) ──────────────────────────

static void ClearSelectionMimes() {
    for (int i = 0; i < len(gSelectionMimes); i++) StrFree(gSelectionMimes[i]);
    VecClear(gSelectionMimes);
}

static void OnDataOfferMime(void* data, wl_data_offer* offer, const char* mime) {
    (void)data;
    if (offer == gDndOffer) {
        if (mime && strcmp(mime, "text/uri-list") == 0) gDndHasUri = true;
        return;
    }
    if (mime) {
        VecAppend(gSelectionMimes, StrDup(Str(mime)));
    }
}

static void OnDataOfferSourceActions(void* data, wl_data_offer* offer, uint32_t actions) {
    (void)data;
    (void)offer;
    (void)actions;
}
static void OnDataOfferAction(void* data, wl_data_offer* offer, uint32_t action) {
    (void)data;
    (void)offer;
    (void)action;
}

static const wl_data_offer_listener kDataOfferListener = {
    .offer = OnDataOfferMime,
    .source_actions = OnDataOfferSourceActions,
    .action = OnDataOfferAction,
};

static void OnDataDeviceOffer(void* data, wl_data_device* dev, wl_data_offer* offer) {
    (void)data;
    (void)dev;
    wl_data_offer_add_listener(offer, &kDataOfferListener, nullptr);
}

static Str ReadOfferFd(wl_data_offer* offer, const char* mime) {
    if (!offer || !gWlDisplay) return {};
    int fds[2];
    if (pipe(fds) != 0) return {};
    wl_data_offer_receive(offer, mime, fds[1]);
    wl_display_flush(gWlDisplay);
    close(fds[1]);

    StrBuilder sb;
    char buf[4096];
    for (;;) {
        struct pollfd pfd = {fds[0], POLLIN, 0};
        int pr = poll(&pfd, 1, 1000);
        if (pr <= 0) break;
        ssize_t n = read(fds[0], buf, sizeof(buf));
        if (n > 0) sb.Append(Str(buf, (int)n));
        else if (n == 0 || errno != EINTR) break;
    }
    close(fds[0]);
    return StrDup(Str(sb.els, len(sb)));
}

static void OnDataDeviceEnter(void* data, wl_data_device* dev, uint32_t serial, wl_surface* surf,
                              wl_fixed_t x, wl_fixed_t y, wl_data_offer* offer) {
    (void)data;
    (void)dev;
    gDndOffer = offer;
    gDndWin = FindWlWindow(surf);
    gDndX = (float)wl_fixed_to_double(x);
    gDndY = (float)wl_fixed_to_double(y);
    if (offer) {
        wl_data_offer_accept(offer, serial, gDndHasUri ? "text/uri-list" : nullptr);
        wl_data_offer_set_actions(offer, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                                  WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    }
}

static void OnDataDeviceLeave(void* data, wl_data_device* dev) {
    (void)data;
    (void)dev;
    if (gDndWin) {
        PlatformInput in = InputFileDrop(FileDropPhase::Exited, gDndX, gDndY, {});
        WindowDispatchInput(gDndWin, &in);
    }
    gDndWin = nullptr;
    gDndOffer = nullptr;
    gDndHasUri = false;
}

static void OnDataDeviceMotion(void* data, wl_data_device* dev, uint32_t time, wl_fixed_t x,
                               wl_fixed_t y) {
    (void)data;
    (void)dev;
    (void)time;
    gDndX = (float)wl_fixed_to_double(x);
    gDndY = (float)wl_fixed_to_double(y);
    if (gDndWin && gDndHasUri) {
        PlatformInput in = InputFileDrop(FileDropPhase::Pending, gDndX, gDndY, {});
        WindowDispatchInput(gDndWin, &in);
    }
}

static void OnDataDeviceDrop(void* data, wl_data_device* dev) {
    (void)data;
    (void)dev;
    if (gDndWin && gDndOffer && gDndHasUri) {
        Str raw = ReadOfferFd(gDndOffer, "text/uri-list");
        if (len(raw) > 0) {
            Arena* scratch = ArenaNew();
            Str list = FileUriListToPaths(scratch, raw);
            Str owned = len(list) > 0 ? StrDup(list) : Str{};
            if (len(owned) > 0) {
                PlatformInput enterIn = InputFileDrop(FileDropPhase::Entered, gDndX, gDndY, owned);
                WindowDispatchInput(gDndWin, &enterIn);
                PlatformInput dropIn = InputFileDrop(FileDropPhase::Submit, gDndX, gDndY, {});
                WindowDispatchInput(gDndWin, &dropIn);
            }
            StrFree(owned);
            ArenaDelete(scratch);
        }
        StrFree(raw);
        wl_data_offer_finish(gDndOffer);
    }
    gDndOffer = nullptr;
    gDndWin = nullptr;
    gDndHasUri = false;
}

static void OnDataDeviceSelection(void* data, wl_data_device* dev, wl_data_offer* offer) {
    (void)data;
    (void)dev;
    if (gSelectionOffer && gSelectionOffer != offer) {
        wl_data_offer_destroy(gSelectionOffer);
    }
    gSelectionOffer = offer;
    if (!offer) ClearSelectionMimes();
}

static const wl_data_device_listener kDataDeviceListener = {
    .data_offer = OnDataDeviceOffer,
    .enter = OnDataDeviceEnter,
    .leave = OnDataDeviceLeave,
    .motion = OnDataDeviceMotion,
    .drop = OnDataDeviceDrop,
    .selection = OnDataDeviceSelection,
};

static void OnDataSourceSend(void* data, wl_data_source* src, const char* mime, int32_t fd) {
    (void)data;
    (void)src;
    Str payload = {};
    if (mime && (strcmp(mime, "text/plain;charset=utf-8") == 0 ||
                 strcmp(mime, "UTF8_STRING") == 0 || strcmp(mime, "text/plain") == 0)) {
        payload = gClipboard;
    } else if (mime && strcmp(mime, "image/png") == 0) {
        payload = gClipboardPng;
    } else if (mime && strcmp(mime, "text/uri-list") == 0) {
        payload = gClipboardPaths;
    }
    if (payload.s && len(payload) > 0) {
        ssize_t written = 0;
        while (written < len(payload)) {
            ssize_t n = write(fd, payload.s + written, (size_t)(len(payload) - written));
            if (n <= 0) break;
            written += n;
        }
    }
    close(fd);
}

static void OnDataSourceCancelled(void* data, wl_data_source* src) {
    (void)data;
    if (gClipboardSource == src) gClipboardSource = nullptr;
    wl_data_source_destroy(src);
}

static void OnDataSourceTarget(void* data, wl_data_source* src, const char* mime) {
    (void)data;
    (void)src;
    (void)mime;
}
static void OnDataSourceDropPerformed(void* data, wl_data_source* src) {
    (void)data;
    (void)src;
}
static void OnDataSourceDndFinished(void* data, wl_data_source* src) {
    (void)data;
    (void)src;
}
static void OnDataSourceAction(void* data, wl_data_source* src, uint32_t action) {
    (void)data;
    (void)src;
    (void)action;
}

static const wl_data_source_listener kDataSourceListener = {
    .target = OnDataSourceTarget,
    .send = OnDataSourceSend,
    .cancelled = OnDataSourceCancelled,
    .dnd_drop_performed = OnDataSourceDropPerformed,
    .dnd_finished = OnDataSourceDndFinished,
    .action = OnDataSourceAction,
};

static void PublishClipboardSource(bool hasText, bool hasPng, bool hasPaths) {
    if (!gWlDataMgr || !gWlDataDevice) return;
    if (gClipboardSource) {
        wl_data_source_destroy(gClipboardSource);
        gClipboardSource = nullptr;
    }
    if (!hasText && !hasPng && !hasPaths) {
        wl_data_device_set_selection(gWlDataDevice, nullptr, gLastSerial);
        return;
    }
    gClipboardSource = wl_data_device_manager_create_data_source(gWlDataMgr);
    if (!gClipboardSource) return;
    wl_data_source_add_listener(gClipboardSource, &kDataSourceListener, nullptr);
    if (hasText) {
        wl_data_source_offer(gClipboardSource, "text/plain;charset=utf-8");
        wl_data_source_offer(gClipboardSource, "UTF8_STRING");
        wl_data_source_offer(gClipboardSource, "text/plain");
    }
    if (hasPng) wl_data_source_offer(gClipboardSource, "image/png");
    if (hasPaths) wl_data_source_offer(gClipboardSource, "text/uri-list");
    wl_data_device_set_selection(gWlDataDevice, gClipboardSource, gLastSerial);
    wl_display_flush(gWlDisplay);
}

void PlatClipboardClear(Window* win) {
    (void)win;
    StrFree(gClipboard);
    StrFree(gClipboardPng);
    StrFree(gClipboardPaths);
    gClipboard = {};
    gClipboardPng = {};
    gClipboardPaths = {};
    gClipboardCut = false;
    PublishClipboardSource(false, false, false);
}

void PlatClipboardSetText(Window* win, Str text) {
    (void)win;
    StrFree(gClipboard);
    StrFree(gClipboardPng);
    StrFree(gClipboardPaths);
    gClipboard = StrDup(text);
    gClipboardPng = {};
    gClipboardPaths = {};
    gClipboardCut = false;
    PublishClipboardSource(len(gClipboard) > 0, false, false);
}

bool PlatClipboardSetImage(Window* win, const uint8_t* png, int pngLen) {
    (void)win;
    if (!png || pngLen <= 0) return false;
    StrFree(gClipboard);
    StrFree(gClipboardPng);
    StrFree(gClipboardPaths);
    gClipboard = {};
    gClipboardPng = StrDup(Str((const char*)png, pngLen));
    gClipboardPaths = {};
    gClipboardCut = false;
    PublishClipboardSource(false, true, false);
    return true;
}

bool PlatClipboardSetPaths(Window* win, Str paths, bool cut) {
    (void)win;
    StrFree(gClipboard);
    StrFree(gClipboardPng);
    StrFree(gClipboardPaths);
    gClipboard = {};
    gClipboardPng = {};
    gClipboardPaths = StrDup(paths);
    gClipboardCut = cut;
    PublishClipboardSource(false, false, len(gClipboardPaths) > 0);
    return true;
}

static bool SelectionHasMime(const char* mime) {
    for (int i = 0; i < len(gSelectionMimes); i++) {
        if (StrEq(gSelectionMimes[i], mime)) return true;
    }
    return false;
}

Str PlatClipboardGetText(Arena* a, Window* win) {
    (void)win;
    if (gClipboardSource && len(gClipboard) > 0) return StrDup(a, gClipboard);
    if (!gSelectionOffer) return {};
    const char* mime = SelectionHasMime("text/plain;charset=utf-8") ? "text/plain;charset=utf-8"
                       : SelectionHasMime("UTF8_STRING")           ? "UTF8_STRING"
                       : SelectionHasMime("text/plain")            ? "text/plain"
                                                                   : nullptr;
    if (!mime) return {};
    Str s = ReadOfferFd(gSelectionOffer, mime);
    Str out = len(s) > 0 ? StrDup(a, s) : Str{};
    StrFree(s);
    return out;
}

ClipboardItem PlatClipboardGetItem(Arena* a, Window* win) {
    ClipboardItem item = {};
    if (gClipboardSource) {
        if (len(gClipboardPaths) > 0) {
            item.text = StrDup(a, gClipboardPaths);
            item.externalPaths = StrDup(a, gClipboardPaths);
            item.externalPathsCut = gClipboardCut;
        } else if (len(gClipboard) > 0) {
            item.text = StrDup(a, gClipboard);
        }
        if (len(gClipboardPng) > 0) {
            Str img = StrDup(a, gClipboardPng);
            item.imageBytes = (const uint8_t*)img.s;
            item.imageBytesLen = len(img);
        }
        return item;
    }
    if (gSelectionOffer && SelectionHasMime("text/uri-list")) {
        Str raw = ReadOfferFd(gSelectionOffer, "text/uri-list");
        if (len(raw) > 0) {
            item.externalPaths = FileUriListToPaths(a, raw);
            item.text = item.externalPaths;
        }
        StrFree(raw);
        if (len(item.externalPaths) > 0) return item;
    }
    if (gSelectionOffer && SelectionHasMime("image/png")) {
        Str raw = ReadOfferFd(gSelectionOffer, "image/png");
        if (len(raw) > 0) {
            Str img = StrDup(a, raw);
            item.imageBytes = (const uint8_t*)img.s;
            item.imageBytesLen = len(img);
        }
        StrFree(raw);
        if (item.imageBytesLen > 0) return item;
    }
    item.text = PlatClipboardGetText(a, win);
    return item;
}

bool PlatClipboardHasPaths(Window* win) {
    (void)win;
    if (gClipboardSource && len(gClipboardPaths) > 0) return true;
    return gSelectionOffer && SelectionHasMime("text/uri-list");
}

// ─── Seat & Output & Registry ────────────────────────────────────────────

static void OnSeatCapabilities(void* data, wl_seat* seat, uint32_t caps) {
    (void)data;
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !gWlPointer) {
        gWlPointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(gWlPointer, &kPointerListener, nullptr);
        if (gCursorShapeMgr && !gCursorShapeDev) {
            gCursorShapeDev = wp_cursor_shape_manager_v1_get_pointer(gCursorShapeMgr, gWlPointer);
        }
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !gWlKeyboard) {
        gWlKeyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(gWlKeyboard, &kKeyboardListener, nullptr);
    }
}

static void OnSeatName(void* data, wl_seat* seat, const char* name) {
    (void)data;
    (void)seat;
    (void)name;
}

static const wl_seat_listener kSeatListener = {
    .capabilities = OnSeatCapabilities,
    .name = OnSeatName,
};

static void OnOutputGeometry(void* data, wl_output* out, int32_t x, int32_t y, int32_t pw,
                             int32_t ph, int32_t subpixel, const char* make, const char* model,
                             int32_t transform) {
    (void)out;
    (void)pw;
    (void)ph;
    (void)subpixel;
    (void)make;
    (void)model;
    (void)transform;
    auto* info = (WlOutputInfo*)data;
    info->x = x;
    info->y = y;
}

static void OnOutputMode(void* data, wl_output* out, uint32_t flags, int32_t w, int32_t h,
                         int32_t refresh) {
    (void)out;
    auto* info = (WlOutputInfo*)data;
    if (flags & WL_OUTPUT_MODE_CURRENT) {
        info->w = w;
        info->h = h;
        if (refresh > 0) info->refreshMHz = refresh;
    }
}

static void OnOutputDone(void* data, wl_output* out) {
    (void)data;
    (void)out;
}

static void OnOutputScale(void* data, wl_output* out, int32_t factor) {
    (void)out;
    auto* info = (WlOutputInfo*)data;
    info->scale = factor > 0 ? factor : 1;
}

static const wl_output_listener kOutputListener = {
    .geometry = OnOutputGeometry,
    .mode = OnOutputMode,
    .done = OnOutputDone,
    .scale = OnOutputScale,
};

static void OnRegistryGlobal(void* data, wl_registry* reg, uint32_t name, const char* iface,
                             uint32_t version) {
    (void)data;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        uint32_t v = version < 4 ? version : 4;
        gWlCompositor = (wl_compositor*)wl_registry_bind(reg, name, &wl_compositor_interface, v);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        gWlShm = (wl_shm*)wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
        uint32_t v = version < 5 ? version : 5;
        gXdgWmBase = (xdg_wm_base*)wl_registry_bind(reg, name, &xdg_wm_base_interface, v);
        xdg_wm_base_add_listener(gXdgWmBase, &kXdgWmBaseListener, nullptr);
    } else if (strcmp(iface, zxdg_decoration_manager_v1_interface.name) == 0) {
        gXdgDecoMgr = (zxdg_decoration_manager_v1*)wl_registry_bind(
            reg, name, &zxdg_decoration_manager_v1_interface, 1);
    } else if (strcmp(iface, wl_seat_interface.name) == 0) {
        uint32_t v = version < 5 ? version : 5;
        gWlSeat = (wl_seat*)wl_registry_bind(reg, name, &wl_seat_interface, v);
        wl_seat_add_listener(gWlSeat, &kSeatListener, nullptr);
    } else if (strcmp(iface, wl_data_device_manager_interface.name) == 0) {
        uint32_t v = version < 3 ? version : 3;
        gWlDataMgr = (wl_data_device_manager*)wl_registry_bind(
            reg, name, &wl_data_device_manager_interface, v);
    } else if (strcmp(iface, wp_cursor_shape_manager_v1_interface.name) == 0) {
        gCursorShapeMgr = (wp_cursor_shape_manager_v1*)wl_registry_bind(
            reg, name, &wp_cursor_shape_manager_v1_interface, 1);
    } else if (strcmp(iface, wl_output_interface.name) == 0) {
        uint32_t v = version < 3 ? version : 3;
        WlOutputInfo info = {};
        info.name = name;
        info.output = (wl_output*)wl_registry_bind(reg, name, &wl_output_interface, v);
        VecAppend(gOutputs, info);
        wl_output_add_listener(info.output, &kOutputListener, &gOutputs[len(gOutputs) - 1]);
    }
}

static void OnRegistryGlobalRemove(void* data, wl_registry* reg, uint32_t name) {
    (void)data;
    (void)reg;
    for (int i = 0; i < len(gOutputs); i++) {
        if (gOutputs[i].name == name) {
            if (gOutputs[i].output) wl_output_destroy(gOutputs[i].output);
            gOutputs[i] = gOutputs[len(gOutputs) - 1];
            VecPop(gOutputs);
            break;
        }
    }
}

static const wl_registry_listener kRegistryListener = {
    .global = OnRegistryGlobal,
    .global_remove = OnRegistryGlobalRemove,
};

// ─── Platform Misc, Accessibility, Dialogs, Window API ───────────────────

int PlatDoubleClickMs() {
    return 400;
}

uint64_t PlatWindowDisplay(Window* win) {
    (void)win;
    return len(gOutputs) > 0 ? (uint64_t)gOutputs[0].name : 0;
}

double PlatDisplayRefreshPeriod(uint64_t display) {
    for (int i = 0; i < len(gOutputs); i++) {
        if ((uint64_t)gOutputs[i].name == display && gOutputs[i].refreshMHz > 0) {
            return 1000.0 / (double)gOutputs[i].refreshMHz;
        }
    }
    return 1.0 / 60.0;
}

void* PlatWindowHandle(Window* win) {
    return win && win->plat ? (void*)win->plat->surface : nullptr;
}

void PlatInstallAccessibilityHitTest(Window* win) {
    (void)win;
}
void PlatAccessibilityTreeChanged(Window* win) {
    if (win) AccessibilityLinuxTreeChanged(win);
}
void PlatAccessibilityAddWindowRoot(Window* win) {
    if (!win || !win->plat) return;
    AccessibilityNode root;
    root.info.role = AccessibilityRole::Window;
    root.info.label = StrDup(win->frameArena, win->plat->accessibilityTitle);
    root.bounds = {0, 0, (float)win->plat->pxW, (float)win->plat->pxH};
    if (!VecInsertAt(win->accessibility, 0, root)) return;
    for (int i = 1; i < len(win->accessibility); i++) {
        ++win->accessibility[i].parent;
    }
}
void PlatAccessibilityFocusChanged(Window* win, int) {
    if (win) AccessibilityLinuxFocusChanged(win);
}
bool AccessibilityLinuxWindowFocused(const Window* win) {
    return win && win->plat && win->plat->accessibilityFocused;
}
bool PlatAccessibilityWanted(Window* win) {
    return win && win->plat && AccessibilityLinuxReady();
}
Point AccessibilityLinuxWindowOrigin(Window* win) {
    (void)win;
    return {0, 0};
}

bool PlatReduceMotion() {
    return false;
}
bool PlatReduceMotionKnown(bool* out) {
    if (out) *out = false;
    return false;
}
void PlatReduceMotionFollow(void (*onChange)(bool reduce)) {
    (void)onChange;
}
WindowButtonLayout WindowGetButtonLayout() {
    return gButtonLayout;
}
WindowButtonSupport WindowGetButtonSupport(Window* win) {
    return win && win->plat ? win->plat->buttonSupport : WindowButtonSupport{};
}
WindowAppearance PlatWindowAppearance() {
    return WindowAppearance::Light;
}
void PlatWatchWindowAppearance() {}

static void XdgOpen(const char* target) {
    pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) {
            execlp("xdg-open", "xdg-open", target, (char*)nullptr);
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
    }
}

void OpenUrl(Str url) {
    if (!url.s || len(url) <= 0 || OpenExternalHooked(url, false)) return;
    TempStr value = StrDupTemp(len(url) < 1023 ? url : Str(url.s, 1023));
    XdgOpen(value.s);
}

void OpenPath(Str path) {
    if (!path.s || len(path) <= 0 || OpenExternalHooked(path, true)) return;
    Str value = StrDup(path);
    XdgOpen(value.s);
    StrFree(value);
}

struct DialogArgv {
    static constexpr int kMax = 64;
    const char* argv[kMax + 1] = {};
    int n = 0;
    void Add(const char* arg) {
        if (n < kMax) argv[n++] = arg;
    }
    void Add(Str arg) { Add(StrDupTemp(arg).s); }
};

static int32_t DialogFilterAt(const PathFilters& filters, int32_t i) {
    int32_t first = filters.index >= 0 && filters.index < filters.count ? filters.index : 0;
    if (i == 0) return first;
    return i <= first ? i - 1 : i;
}

static void DialogAddFilters(DialogArgv* zenity, StrBuilder* kdialog, const PathFilters& filters) {
    for (int32_t i = 0; i < filters.count; i++) {
        const PathFilter& f = filters.items[DialogFilterAt(filters, i)];
        TempStr pats = StrDupTemp(StrReplaceAll(f.patterns, StrL(";"), StrL(" ")));
        zenity->Add(fmt("--file-filter=%s | %s", f.name, pats));
        if (len(kdialog) > 0) kdialog->AppendChar('\n');
        kdialog->Append(fmt("%s|%s", pats, f.name));
    }
}

static bool gLastPromptFailed = false;

bool PlatLastPromptFailed() {
    return gLastPromptFailed;
}

static bool HasPortalFileChooser() {
    GError* err = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (err) g_error_free(err);
    if (!bus) return false;
    err = nullptr;
    GVariant* res = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", "org.freedesktop.portal.FileChooser", "version"),
        G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &err);
    g_object_unref(bus);
    if (err) g_error_free(err);
    if (!res) return false;
    g_variant_unref(res);
    return true;
}

static bool HasExeInPath(const char* name) {
    const char* pathEnv = getenv("PATH");
    if (!pathEnv) return false;
    const char* p = pathEnv;
    while (*p) {
        const char* colon = strchr(p, ':');
        size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
        if (dlen > 0 && dlen + strlen(name) + 2 < 4096) {
            char full[4096];
            memcpy(full, p, dlen);
            full[dlen] = '/';
            strcpy(full + dlen + 1, name);
            if (access(full, X_OK) == 0) return true;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return false;
}

bool PlatHasOsFilePicker() {
    if (HasPortalFileChooser()) return true;
    return HasExeInPath("zenity") || HasExeInPath("kdialog");
}

struct PortalResponseState {
    bool done = false;
    uint32_t code = 2;
    StrBuilder paths;
};

static void OnPortalFileChooserResponse(GDBusConnection* conn, const gchar* sender,
                                        const gchar* objPath, const gchar* iface,
                                        const gchar* signal, GVariant* params, gpointer userData) {
    (void)conn;
    (void)sender;
    (void)objPath;
    (void)iface;
    (void)signal;
    auto* st = (PortalResponseState*)userData;
    if (!st || st->done) return;
    guint32 resp = 2;
    GVariant* results = nullptr;
    g_variant_get(params, "(u@a{sv})", &resp, &results);
    st->code = resp;
    if (resp == 0 && results) {
        GVariant* uris = g_variant_lookup_value(results, "uris", G_VARIANT_TYPE_STRING_ARRAY);
        if (uris) {
            GVariantIter iter;
            const gchar* uri = nullptr;
            g_variant_iter_init(&iter, uris);
            while (g_variant_iter_next(&iter, "&s", &uri)) {
                if (!uri) continue;
                gchar* filename = g_filename_from_uri(uri, nullptr, nullptr);
                if (filename) {
                    if (len(st->paths) > 0) st->paths.AppendChar('\n');
                    st->paths.Append(Str(filename));
                    g_free(filename);
                }
            }
            g_variant_unref(uris);
        }
    }
    if (results) g_variant_unref(results);
    st->done = true;
}

static GVariant* BuildPortalFilters(const PathFilters& filters) {
    if (filters.count <= 0) return nullptr;
    GVariantBuilder list;
    g_variant_builder_init(&list, G_VARIANT_TYPE("a(sa(us))"));
    for (int32_t i = 0; i < filters.count; i++) {
        const PathFilter& f = filters.items[DialogFilterAt(filters, i)];
        TempStr name = StrDupTemp(len(f.name) > 0 ? f.name : StrL("All files"));
        GVariantBuilder pats;
        g_variant_builder_init(&pats, G_VARIANT_TYPE("a(us)"));
        int start = 0;
        int nAdded = 0;
        for (int j = 0; j <= len(f.patterns); j++) {
            if (j < len(f.patterns) && f.patterns.s[j] != ';' && f.patterns.s[j] != ' ') {
                continue;
            }
            if (j > start) {
                TempStr pat = StrDupTemp(Str(f.patterns.s + start, j - start));
                g_variant_builder_add(&pats, "(us)", (guint32)0, pat.s);
                nAdded++;
            }
            start = j + 1;
        }
        if (nAdded == 0) {
            g_variant_builder_add(&pats, "(us)", (guint32)0, "*");
        }
        g_variant_builder_add(&list, "(sa(us))", name.s, &pats);
    }
    return g_variant_builder_end(&list);
}

static TempStr RunPortalFileChooserTemp(bool isSave, Str title, Str dir, Str suggestedName,
                                        bool dirsOnly, bool multiple, const PathFilters& filters,
                                        bool* failedOut) {
    *failedOut = true;
    GError* err = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (err) g_error_free(err);
    if (!bus) return {};

    const gchar* unique = g_dbus_connection_get_unique_name(bus);
    if (!unique || unique[0] != ':') {
        g_object_unref(bus);
        return {};
    }
    char senderSanitized[128] = {};
    size_t si = 0;
    for (const char* p = unique + 1; *p && si + 1 < sizeof(senderSanitized); p++) {
        senderSanitized[si++] = (*p == '.') ? '_' : *p;
    }

    static uint32_t sTokenSeq = 1;
    char token[64] = {};
    snprintf(token, sizeof(token), "sumatrapdf_%u_%u", (unsigned)getpid(), sTokenSeq++);

    char expectedPath[256] = {};
    snprintf(expectedPath, sizeof(expectedPath), "/org/freedesktop/portal/desktop/request/%s/%s",
             senderSanitized, token);

    PortalResponseState state;
    guint subId = g_dbus_connection_signal_subscribe(
        bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request", "Response",
        expectedPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, OnPortalFileChooserResponse,
        &state, nullptr);

    GVariantBuilder optsBuilder;
    g_variant_builder_init(&optsBuilder, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&optsBuilder, "{sv}", "handle_token", g_variant_new_string(token));
    g_variant_builder_add(&optsBuilder, "{sv}", "modal", g_variant_new_boolean(TRUE));
    if (!isSave) {
        if (dirsOnly) {
            g_variant_builder_add(&optsBuilder, "{sv}", "directory", g_variant_new_boolean(TRUE));
        }
        if (multiple) {
            g_variant_builder_add(&optsBuilder, "{sv}", "multiple", g_variant_new_boolean(TRUE));
        }
    } else if (len(suggestedName) > 0) {
        TempStr sn = StrDupTemp(suggestedName);
        g_variant_builder_add(&optsBuilder, "{sv}", "current_name", g_variant_new_string(sn.s));
    }
    if (len(dir) > 0) {
        TempStr d = StrDupTemp(dir);
        g_variant_builder_add(&optsBuilder, "{sv}", "current_folder",
                              g_variant_new_bytestring(d.s));
    }
    if (!dirsOnly) {
        if (GVariant* pf = BuildPortalFilters(filters)) {
            g_variant_builder_add(&optsBuilder, "{sv}", "filters", pf);
        }
    }

    TempStr titleZ = StrDupTemp(len(title) > 0 ? title : (isSave ? StrL("Save File") : StrL("Open")));
    const char* method = isSave ? "SaveFile" : "OpenFile";
    err = nullptr;
    GVariant* callRes = g_dbus_connection_call_sync(
        bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.FileChooser", method,
        g_variant_new("(ss@a{sv})", "", titleZ.s, g_variant_builder_end(&optsBuilder)),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 10000, nullptr, &err);
    if (err || !callRes) {
        if (err) {
            logf("Portal FileChooser.%s failed: %s\n", Str(method),
                 Str(err->message ? err->message : ""));
            g_error_free(err);
        }
        g_dbus_connection_signal_unsubscribe(bus, subId);
        g_object_unref(bus);
        return {};
    }

    const gchar* actualPath = nullptr;
    g_variant_get(callRes, "(&o)", &actualPath);
    if (actualPath && strcmp(actualPath, expectedPath) != 0) {
        g_dbus_connection_signal_unsubscribe(bus, subId);
        subId = g_dbus_connection_signal_subscribe(
            bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request", "Response",
            actualPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, OnPortalFileChooserResponse,
            &state, nullptr);
    }
    g_variant_unref(callRes);

    // Pump GLib main context + Wayland ping/pong while the portal dialog is open.
    int wlFd = gWlDisplay ? wl_display_get_fd(gWlDisplay) : -1;
    while (!state.done) {
        while (g_main_context_iteration(nullptr, FALSE)) {
        }
        if (state.done) break;
        if (gWlDisplay) {
            if (wl_display_prepare_read(gWlDisplay) == 0) {
                wl_display_flush(gWlDisplay);
                struct pollfd pfd = {wlFd, POLLIN, 0};
                if (poll(&pfd, 1, 20) > 0 && (pfd.revents & POLLIN)) {
                    wl_display_read_events(gWlDisplay);
                } else {
                    wl_display_cancel_read(gWlDisplay);
                }
            }
            wl_display_dispatch_pending(gWlDisplay);
        } else {
            g_main_context_iteration(nullptr, TRUE);
        }
    }

    g_dbus_connection_signal_unsubscribe(bus, subId);
    g_object_unref(bus);
    *failedOut = false;
    if (state.code != 0 || len(state.paths) == 0) return {};
    return StrDupTemp(Str(state.paths.els, len(state.paths)));
}

static TempStr RunPathDialogTemp(DialogArgv* zenity, DialogArgv* kdialog, int maxBytes,
                                 bool* failedOut) {
    *failedOut = false;
    const char* const* argv = zenity->argv;
    int pfd[2] = {-1, -1};
    if (pipe(pfd) != 0) {
        *failedOut = true;
        return {};
    }
    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        execvp(argv[0], (char* const*)argv);
        if (kdialog && kdialog->n > 0) {
            execvp(kdialog->argv[0], (char* const*)kdialog->argv);
        }
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) {
        close(pfd[0]);
        *failedOut = true;
        return {};
    }
    StrBuilder out;
    char buf[512];
    ssize_t n = 0;
    while ((n = read(pfd[0], buf, sizeof(buf))) > 0) {
        if (len(out) + n <= maxBytes) out.Append(Str(buf, (int)n));
    }
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
        *failedOut = true;
        return {};
    }
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) return {};
    Str s(out.els, len(out));
    while (len(s) > 0 && (s.s[len(s) - 1] == '\n' || s.s[len(s) - 1] == '\r')) {
        s = Str(s.s, len(s) - 1);
    }
    return StrDupTemp(s);
}

TempStr PromptForPathTemp(Window* win, const PathPrompt& opts) {
    (void)win;
    gLastPromptFailed = false;
    if (opts.filters.chosen) *opts.filters.chosen = -1;
    bool dirs = opts.directories && !opts.files;

    bool portalFailed = false;
    TempStr portalPath = RunPortalFileChooserTemp(false, opts.title, opts.directory, {}, dirs,
                                                  opts.multiple, opts.filters, &portalFailed);
    if (!portalFailed) return portalPath;

    DialogArgv zenity;
    zenity.Add("zenity");
    zenity.Add("--file-selection");
    if (len(opts.title) > 0) zenity.Add(fmt("--title=%s", opts.title));
    if (len(opts.directory) > 0) {
        zenity.Add(fmt("--filename=%s/", opts.directory));
    }
    if (dirs) zenity.Add("--directory");
    if (opts.multiple) {
        zenity.Add("--multiple");
        zenity.Add("--separator=\n");
    }
    StrBuilder kfilter;
    DialogAddFilters(&zenity, &kfilter, opts.filters);

    DialogArgv kdialog;
    kdialog.Add("kdialog");
    kdialog.Add(dirs ? "--getexistingdirectory" : "--getopenfilename");
    kdialog.Add(len(opts.directory) > 0 ? opts.directory : Str("."));
    if (!dirs && len(kfilter) > 0) kdialog.Add(Str(kfilter.els, len(kfilter)));
    if (opts.multiple) kdialog.Add("--multiple");
    return RunPathDialogTemp(&zenity, &kdialog, opts.multiple ? 32768 : kMaxPath - 1,
                             &gLastPromptFailed);
}

TempStr PromptForNewPathTemp(Window* win, const NewPathPrompt& opts) {
    (void)win;
    gLastPromptFailed = false;
    if (opts.filters.chosen) *opts.filters.chosen = -1;

    bool portalFailed = false;
    TempStr portalPath = RunPortalFileChooserTemp(true, opts.title, opts.directory,
                                                  opts.suggestedName, false, false, opts.filters,
                                                  &portalFailed);
    if (!portalFailed) return portalPath;

    DialogArgv zenity;
    zenity.Add("zenity");
    zenity.Add("--file-selection");
    zenity.Add("--save");
    zenity.Add("--confirm-overwrite");
    if (len(opts.title) > 0) zenity.Add(fmt("--title=%s", opts.title));
    if (len(opts.directory) > 0 && len(opts.suggestedName) > 0) {
        zenity.Add(fmt("--filename=%s/%s", opts.directory, opts.suggestedName));
    } else if (len(opts.directory) > 0) {
        zenity.Add(fmt("--filename=%s/", opts.directory));
    } else if (len(opts.suggestedName) > 0) {
        zenity.Add(fmt("--filename=%s", opts.suggestedName));
    }
    StrBuilder kfilter;
    DialogAddFilters(&zenity, &kfilter, opts.filters);

    DialogArgv kdialog;
    kdialog.Add("kdialog");
    kdialog.Add("--getsavefilename");
    kdialog.Add(len(opts.directory) > 0 ? opts.directory : Str("."));
    if (len(kfilter) > 0) kdialog.Add(Str(kfilter.els, len(kfilter)));
    return RunPathDialogTemp(&zenity, &kdialog, kMaxPath - 1, &gLastPromptFailed);
}

void PlatSetMouseCapture(Window* win, bool capture) {
    (void)win;
    (void)capture;
}

void AppQuit(Window* win) {
    if (win && win->plat) {
        DestroyPlatWindow(win);
    }
}

bool WindowClientDecorated(Window* win) {
    return ClientDecorated(win);
}

float WindowScaleFactor(Window* win) {
    return win && win->plat ? (float)win->plat->scale : 1.0f;
}

TempStr WindowCapturePngTemp(Window* win, Str path, bool allWindows) {
    (void)allWindows;
    if (!win || !win->plat) return StrL("ERR no-window");
    PlatWindow* pw = win->plat;
    int idx = pw->lastPresented >= 0 ? pw->lastPresented : 0;
    cairo_surface_t* surf = pw->bufs[idx].cairo;
    if (!surf) {
        Redraw(win);
        idx = pw->lastPresented >= 0 ? pw->lastPresented : 0;
        surf = pw->bufs[idx].cairo;
    }
    if (!surf) return StrL("ERR no-surface");
    TempStr outPath = StrDupTemp(path);
    cairo_status_t st = cairo_surface_write_to_png(surf, outPath.s);
    if (st != CAIRO_STATUS_SUCCESS) return StrL("ERR write");
    return WindowCaptureOkTemp(pw->pxW, pw->pxH, 1, 1, 0);
}

void AppActivate(Window* win) {
    (void)win;
}

void AppMinimize(Window* win) {
    if (win && win->plat && win->plat->xdgToplevel) {
        xdg_toplevel_set_minimized(win->plat->xdgToplevel);
    }
}

ScreenBounds WindowContentBounds(Window* win) {
    if (!win || !win->plat) return {};
    return {0, 0, win->plat->dipW, win->plat->dipH};
}

ScreenBounds WindowFrameBounds(Window* win) {
    return WindowContentBounds(win);
}

void WindowSetFrameBounds(Window* win, ScreenBounds outer) {
    if (!win || !win->plat) return;
    if (outer.w > 0 && outer.h > 0) {
        win->plat->dipW = outer.w;
        win->plat->dipH = outer.h;
        win->plat->pxW = outer.w * win->plat->scale;
        win->plat->pxH = outer.h * win->plat->scale;
        FrameConfigured(win);
        win->dirty = true;
    }
}

ScreenBounds WindowFrameForContent(Window* nearby, const WinOpts& opts, ScreenBounds content) {
    (void)nearby;
    (void)opts;
    return content;
}

ScreenBounds WindowDisplayBounds(Window* win) {
    (void)win;
    if (len(gOutputs) > 0) {
        return {gOutputs[0].x, gOutputs[0].y, gOutputs[0].w, gOutputs[0].h};
    }
    return {0, 0, 1920, 1080};
}

ScreenBounds WindowDisplayVisibleBounds(Window* win) {
    return WindowDisplayBounds(win);
}

Window* WindowAtPoint(Window* win, Point pt, Point* out) {
    if (out) *out = pt;
    return win;
}

void PlatWindowShow(Window* win, bool visible, bool activate) {
    (void)activate;
    if (!win || !win->plat) return;
    win->plat->visible = visible;
    if (visible) {
        win->dirty = true;
        if (win->plat->surface && !win->plat->configured) {
            wl_surface_commit(win->plat->surface);
            wl_display_flush(gWlDisplay);
        }
    } else if (win->plat->surface) {
        wl_surface_attach(win->plat->surface, nullptr, 0, 0);
        wl_surface_commit(win->plat->surface);
        wl_display_flush(gWlDisplay);
    }
}

bool WindowIsVisible(Window* win) {
    return win && win->plat && win->plat->visible;
}

void WindowActivateInApp(Window* win) {
    (void)win;
}

bool WindowIsActive(Window* win) {
    return win && win->active;
}

void PlatWindowSetParent(Window* win, Window* parent) {
    if (win && win->plat && win->plat->xdgToplevel) {
        xdg_toplevel* ptl = (parent && parent->plat) ? parent->plat->xdgToplevel : nullptr;
        xdg_toplevel_set_parent(win->plat->xdgToplevel, ptl);
    }
}

void PlatWindowSetModal(Window* dlg, Window* parent, bool on) {
    if (on) PlatWindowSetParent(dlg, parent);
}

void WindowSetMinSize(Window* win, Size content) {
    if (win && win->plat && win->plat->xdgToplevel) {
        xdg_toplevel_set_min_size(win->plat->xdgToplevel, (int32_t)content.w, (int32_t)content.h);
    }
}

void WindowSetMaxSize(Window* win, Size content) {
    if (win && win->plat && win->plat->xdgToplevel) {
        xdg_toplevel_set_max_size(win->plat->xdgToplevel, (int32_t)content.w, (int32_t)content.h);
    }
}

void WindowSetFrameAppearance(Window* win, FrameAppearance appearance) {
    (void)win;
    (void)appearance;
}

void AppToggleMaximize(Window* win) {
    if (!win || !win->plat || !win->plat->xdgToplevel) return;
    if (win->maximized) {
        xdg_toplevel_unset_maximized(win->plat->xdgToplevel);
    } else {
        xdg_toplevel_set_maximized(win->plat->xdgToplevel);
    }
}

void WindowSetFullScreen(Window* win, bool fullScreen) {
    if (!win || !win->plat || !win->plat->xdgToplevel) return;
    if (fullScreen) {
        xdg_toplevel_set_fullscreen(win->plat->xdgToplevel, nullptr);
    } else {
        xdg_toplevel_unset_fullscreen(win->plat->xdgToplevel);
    }
}

void AppWindowSetOpacity(Window* win, int percent) {
    (void)win;
    (void)percent;
}

bool PlatWindowCanBeTransparent() {
    return true;
}

void AppWindowSetClickThrough(Window* win, bool on) {
    (void)win;
    (void)on;
}

void AppDrag(Window* win) {
    if (win && win->plat && win->plat->xdgToplevel && gWlSeat && gLastPointerSerial) {
        WindowCancelPointerGesture(win);
        xdg_toplevel_move(win->plat->xdgToplevel, gWlSeat, gLastPointerSerial);
    }
}

void AppSetTitle(Window* win, Str title) {
    if (!win || !win->plat) return;
    StrFree(win->plat->accessibilityTitle);
    win->plat->accessibilityTitle = StrDup(title);
    if (win->plat->xdgToplevel) {
        TempStr t = StrDupTemp(title);
        xdg_toplevel_set_title(win->plat->xdgToplevel, t.s ? t.s : "");
    }
}

void PlatSetTimer(Window* win, int ms) {
    if (!win || !win->plat) return;
    PlatWindow* pw = win->plat;
    bool wants = WindowWantsFrames(win);
    if (wants && !win->displayPaced) {
        pw->framePeriod = PlatDisplayRefreshPeriod(PlatWindowDisplay(win));
    }
    ms = WindowSetDisplayPaced(win, wants, ms);
    pw->nextTick = ms > 0 ? TimeNow() + ms / 1000.0 : 0;
    if (!wants) {
        pw->nextFrame = 0;
    } else if (pw->nextFrame <= 0) {
        pw->nextFrame = DisplayGridNext(TimeNow(), pw->framePeriod);
    }
}

// ─── Init / Shutdown / WindowOpen / AppRun ───────────────────────────────

bool PlatInit(App* app) {
    WakeInit();
    if (gWlDisplay) return true;
    setlocale(LC_ALL, "");

    gWlDisplay = wl_display_connect(nullptr);
    if (!gWlDisplay) {
        logf("wl_display_connect failed: WAYLAND_DISPLAY not available?\n");
        return false;
    }
    gWlApp = app;
    gXkbCtx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    gWlRegistry = wl_display_get_registry(gWlDisplay);
    wl_registry_add_listener(gWlRegistry, &kRegistryListener, nullptr);
    wl_display_roundtrip(gWlDisplay);
    wl_display_roundtrip(gWlDisplay);

    if (gWlDataMgr && gWlSeat) {
        gWlDataDevice = wl_data_device_manager_get_data_device(gWlDataMgr, gWlSeat);
        wl_data_device_add_listener(gWlDataDevice, &kDataDeviceListener, nullptr);
    }
    if (!gWlCompositor || !gWlShm || !gXdgWmBase) {
        logf("Wayland compositor missing required globals (compositor/shm/xdg_wm_base)\n");
        return false;
    }
    return true;
}

void PlatShutdown(App* app) {
    if (gWlApp == app) gWlApp = nullptr;
    AccessibilityLinuxShutdown();
    WakeShutdown();
    StrFree(gClipboard);
    StrFree(gClipboardPng);
    StrFree(gClipboardPaths);
    gClipboard = {};
    gClipboardPng = {};
    gClipboardPaths = {};
    ClearSelectionMimes();
    if (gClipboardSource) {
        wl_data_source_destroy(gClipboardSource);
        gClipboardSource = nullptr;
    }
    if (gSelectionOffer) {
        wl_data_offer_destroy(gSelectionOffer);
        gSelectionOffer = nullptr;
    }
    if (gWlDataDevice) {
        wl_data_device_destroy(gWlDataDevice);
        gWlDataDevice = nullptr;
    }
    if (gWlDataMgr) {
        wl_data_device_manager_destroy(gWlDataMgr);
        gWlDataMgr = nullptr;
    }
    if (gCursorShapeDev) {
        wp_cursor_shape_device_v1_destroy(gCursorShapeDev);
        gCursorShapeDev = nullptr;
    }
    if (gCursorShapeMgr) {
        wp_cursor_shape_manager_v1_destroy(gCursorShapeMgr);
        gCursorShapeMgr = nullptr;
    }
    if (gCursorSurface) {
        wl_surface_destroy(gCursorSurface);
        gCursorSurface = nullptr;
    }
    if (gCursorTheme) {
        wl_cursor_theme_destroy(gCursorTheme);
        gCursorTheme = nullptr;
    }
    if (gWlPointer) {
        wl_pointer_destroy(gWlPointer);
        gWlPointer = nullptr;
    }
    if (gWlKeyboard) {
        wl_keyboard_destroy(gWlKeyboard);
        gWlKeyboard = nullptr;
    }
    if (gWlSeat) {
        wl_seat_destroy(gWlSeat);
        gWlSeat = nullptr;
    }
    if (gXkbState) {
        xkb_state_unref(gXkbState);
        gXkbState = nullptr;
    }
    if (gXkbKeymap) {
        xkb_keymap_unref(gXkbKeymap);
        gXkbKeymap = nullptr;
    }
    if (gXkbCtx) {
        xkb_context_unref(gXkbCtx);
        gXkbCtx = nullptr;
    }
    for (int i = 0; i < len(gOutputs); i++) {
        if (gOutputs[i].output) wl_output_destroy(gOutputs[i].output);
    }
    VecReset(gOutputs);
    if (gXdgDecoMgr) {
        zxdg_decoration_manager_v1_destroy(gXdgDecoMgr);
        gXdgDecoMgr = nullptr;
    }
    if (gXdgWmBase) {
        xdg_wm_base_destroy(gXdgWmBase);
        gXdgWmBase = nullptr;
    }
    if (gWlShm) {
        wl_shm_destroy(gWlShm);
        gWlShm = nullptr;
    }
    if (gWlCompositor) {
        wl_compositor_destroy(gWlCompositor);
        gWlCompositor = nullptr;
    }
    if (gWlRegistry) {
        wl_registry_destroy(gWlRegistry);
        gWlRegistry = nullptr;
    }
    if (gWlDisplay) {
        wl_display_disconnect(gWlDisplay);
        gWlDisplay = nullptr;
    }
}

Window* WindowOpen(App* app, Str title, int dipW, int dipH, WinOpts opts) {
    if (!PlatInit(app)) return nullptr;
    Window* win = WindowAlloc(app, opts);
    if (!win) return nullptr;

    auto* pw = new PlatWindow();
    if (!opts.bounds.IsEmpty()) {
        if (opts.bounds.w > 0) dipW = opts.bounds.w;
        if (opts.bounds.h > 0) dipH = opts.bounds.h;
    }
    pw->dipW = dipW > 0 ? dipW : 800;
    pw->dipH = dipH > 0 ? dipH : 600;
    pw->scale = len(gOutputs) > 0 && gOutputs[0].scale > 0 ? gOutputs[0].scale : 1;
    pw->pxW = pw->dipW * pw->scale;
    pw->pxH = pw->dipH * pw->scale;
    pw->visible = opts.show;
    win->plat = pw;

    pw->surface = wl_compositor_create_surface(gWlCompositor);
    if (!pw->surface) {
        delete pw;
        win->plat = nullptr;
        return nullptr;
    }
    wl_surface_add_listener(pw->surface, &kSurfaceListener, win);

    pw->xdgSurface = xdg_wm_base_get_xdg_surface(gXdgWmBase, pw->surface);
    xdg_surface_add_listener(pw->xdgSurface, &kXdgSurfaceListener, win);

    if (opts.kind == WindowKind::PopUp && opts.parent && opts.parent->plat &&
        opts.parent->plat->xdgSurface) {
        pw->xdgPositioner = xdg_wm_base_create_positioner(gXdgWmBase);
        xdg_positioner_set_size(pw->xdgPositioner, pw->dipW, pw->dipH);
        int ax = opts.bounds.x > 0 ? opts.bounds.x : 0;
        int ay = opts.bounds.y > 0 ? opts.bounds.y : 0;
        xdg_positioner_set_anchor_rect(pw->xdgPositioner, ax, ay, 1, 1);
        xdg_positioner_set_anchor(pw->xdgPositioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
        xdg_positioner_set_gravity(pw->xdgPositioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
        xdg_positioner_set_constraint_adjustment(
            pw->xdgPositioner,
            XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y |
                XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X |
                XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y);
        pw->xdgPopup =
            xdg_surface_get_popup(pw->xdgSurface, opts.parent->plat->xdgSurface, pw->xdgPositioner);
        xdg_popup_add_listener(pw->xdgPopup, &kXdgPopupListener, win);
    } else {
        pw->xdgToplevel = xdg_surface_get_toplevel(pw->xdgSurface);
        xdg_toplevel_add_listener(pw->xdgToplevel, &kXdgToplevelListener, win);
        xdg_toplevel_set_app_id(pw->xdgToplevel, "sumatrapdf");
        AppSetTitle(win, title);
        if (opts.parent && opts.parent->plat && opts.parent->plat->xdgToplevel) {
            xdg_toplevel_set_parent(pw->xdgToplevel, opts.parent->plat->xdgToplevel);
        }
        if (gXdgDecoMgr) {
            pw->decoration =
                zxdg_decoration_manager_v1_get_toplevel_decoration(gXdgDecoMgr, pw->xdgToplevel);
            zxdg_toplevel_decoration_v1_add_listener(pw->decoration, &kDecoListener, win);
            uint32_t wantMode = (opts.clientTitleBar || opts.borderless)
                                    ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                    : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
            zxdg_toplevel_decoration_v1_set_mode(pw->decoration, wantMode);
        }
        WindowSetMinSize(win, opts.minSize);
        WindowSetMaxSize(win, opts.maxSize);
    }

    if (opts.show) {
        WindowModalTake(win);
        wl_surface_commit(pw->surface);
        wl_display_flush(gWlDisplay);
    }
    PlatSetTimer(win, WindowTimerMs(win));
    return win;
}

template <typename ExtraFd>
static short PollWaylandAndAll(int wlFd, int timeoutMs, ExtraFd* extra, int nExtra) {
    static Vec<struct pollfd> pfd;
    VecClear(pfd);
    int accessibilityFd = AccessibilityLinuxFd();
    VecAppend(pfd, pollfd{wlFd, POLLIN, 0});
    int wakeIdx = -1;
    if (gWakeFd[0] >= 0) {
        wakeIdx = len(pfd);
        VecAppend(pfd, pollfd{gWakeFd[0], POLLIN, 0});
    }
    if (accessibilityFd >= 0) {
        VecAppend(pfd, pollfd{accessibilityFd, POLLIN, 0});
    }
    (void)wakeIdx;
    int own = len(pfd);
    for (int i = 0; i < nExtra; i++) {
        VecAppend(pfd, pollfd{extra[i].fd, (short)extra[i].events, 0});
    }
    if (poll(pfd.els, (nfds_t)len(pfd), timeoutMs) < 0) {
        VecClear(pfd);
        return 0;
    }
    for (int i = 0; i < nExtra; i++) {
        extra[i].revents = own + i < len(pfd) ? (uint16_t)pfd.els[own + i].revents : 0;
    }
    return len(pfd) > 0 ? pfd.els[0].revents : 0;
}

int AppRun(App* app) {
    if (!app || !gWlDisplay) return 1;

    GMainContext* context = g_main_context_default();
    bool watchAccessibility = g_main_context_acquire(context);
    Vec<GPollFD> contextFds;
    if (watchAccessibility) {
        g_main_context_push_thread_default(context);
    }

    int wlFd = wl_display_get_fd(gWlDisplay);
    while (AppAnyWindowOpen(app)) {
        if (wl_display_dispatch_pending(gWlDisplay) < 0) break;
        if (!AppAnyWindowOpen(app)) break;

        RunLoopRedrawDirty<PlatWindow>(app, Redraw);
        if (!AppAnyWindowOpen(app)) break;

        bool anyDirty = false;
        double waitS = RunLoopWaitFor<PlatWindow>(app, &anyDirty);
        if (gRepeatKey && gKeyboardWin && gRepeatRate > 0) {
            double rem = gRepeatNextTime - TimeNow();
            if (rem < 0) rem = 0;
            if (waitS < 0 || rem < waitS) waitS = rem;
        }

        bool idle = !anyDirty && ExecQueued() == 0;
        if (wl_display_prepare_read(gWlDisplay) != 0) {
            // Wayland events already queued; dispatch them without blocking.
            if (wl_display_dispatch_pending(gWlDisplay) < 0) break;
        } else {
            if (wl_display_flush(gWlDisplay) < 0 && errno != EAGAIN) {
                wl_display_cancel_read(gWlDisplay);
                break;
            }
            PlatPollFd* extra = nullptr;
            int extraTimeoutMs = -1;
            int nExtra = gLoopPrepare ? gLoopPrepare(&extra, &extraTimeoutMs) : 0;
            int timeoutMs = idle && waitS > 0 ? (int)(waitS * 1000.0) : 0;

            short wlRevents = 0;
            bool dispatchExtra = false;
            bool dispatchGlib = false;
            int glibPriority = 0;
            int glibCount = 0;
            if (nExtra > 0) {
                if (extraTimeoutMs >= 0 && extraTimeoutMs < timeoutMs) timeoutMs = extraTimeoutMs;
                wlRevents = PollWaylandAndAll(wlFd, timeoutMs, extra, nExtra);
                dispatchExtra = true;
            } else if (watchAccessibility) {
                int contextTimeout = -1;
                g_main_context_prepare(context, &glibPriority);
                for (;;) {
                    glibCount = g_main_context_query(context, glibPriority, &contextTimeout,
                                                     contextFds.els, len(contextFds));
                    if (glibCount <= len(contextFds)) break;
                    if (!VecResize(contextFds, glibCount)) {
                        glibCount = 0;
                        break;
                    }
                }
                if (contextTimeout >= 0) timeoutMs = std::min(timeoutMs, contextTimeout);
                wlRevents = PollWaylandAndAll(wlFd, timeoutMs, contextFds.els, glibCount);
                dispatchGlib = true;
            } else {
                wlRevents = PollWaylandAndAll<GPollFD>(wlFd, timeoutMs, nullptr, 0);
            }

            if (wlRevents & POLLIN) {
                if (wl_display_read_events(gWlDisplay) < 0) break;
            } else {
                wl_display_cancel_read(gWlDisplay);
            }
            if (dispatchExtra) {
                gLoopDispatch();
            } else if (dispatchGlib &&
                       g_main_context_check(context, glibPriority, contextFds.els, glibCount)) {
                g_main_context_dispatch(context);
            }
            if (wl_display_dispatch_pending(gWlDisplay) < 0) break;
        }

        if (gRepeatKey && gKeyboardWin && gRepeatRate > 0) {
            double now = TimeNow();
            if (now >= gRepeatNextTime) {
                DispatchWlKey(gKeyboardWin, gRepeatKey, true, true);
                gRepeatNextTime = now + 1.0 / (double)gRepeatRate;
            }
        }

        WakeConsume();
        AccessibilityLinuxPump();
        ExecDrain();
        RunLoopTickDue<PlatWindow>(app);
    }

    if (watchAccessibility) {
        g_main_context_pop_thread_default(context);
        g_main_context_release(context);
        VecReset(contextFds);
    }
    return app->exitCode;
}
