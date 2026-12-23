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
    Window* win = nullptr;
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
    int32_t transform = WL_OUTPUT_TRANSFORM_NORMAL;
};

struct WlOfferData {
    wl_data_offer* offer = nullptr;
    Vec<Str> mimes;
    bool hasUriList = false;
};

struct WlActivationReq {
    xdg_activation_token_v1* token = nullptr;
    Window* targetWin = nullptr;
};

struct PlatWindow {
    wl_surface* surface = nullptr;
    xdg_surface* xdgSurface = nullptr;
    xdg_toplevel* xdgToplevel = nullptr;
    xdg_popup* xdgPopup = nullptr;
    xdg_positioner* xdgPositioner = nullptr;
    zxdg_toplevel_decoration_v1* decoration = nullptr;
    xdg_dialog_v1* xdgDialog = nullptr;
    wp_alpha_modifier_surface_v1* alphaSurface = nullptr;
    wl_callback* frameCb = nullptr;

    WlShmBuf bufs[3] = {};
    int lastPresented = -1;
    Vec<wl_output*> outputs;

    bool configured = false;
    bool waitFrame = false;
    bool deferredRedraw = false;
    bool visible = false;
    bool closed = false;
    bool serverDecorated = false;
    bool decoConfigured = false;
    bool isModal = false;
    bool clickThrough = false;
    int opacityPercent = 100;
    uint32_t repositionToken = 0;

    bool accessibilityFocused = false;
    Str accessibilityTitle = {};

    int posX = 0;
    int posY = 0;
    int dipW = 800;
    int dipH = 600;
    int savedNormalW = 800;
    int savedNormalH = 600;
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
static uint32_t gXdgWmBaseVersion = 0;
static zxdg_decoration_manager_v1* gXdgDecoMgr = nullptr;
static xdg_activation_v1* gXdgActivation = nullptr;
static xdg_wm_dialog_v1* gXdgDialogWm = nullptr;
static wp_alpha_modifier_v1* gAlphaModifierMgr = nullptr;
static wl_seat* gWlSeat = nullptr;
static wl_pointer* gWlPointer = nullptr;
static wl_keyboard* gWlKeyboard = nullptr;
static wl_data_device_manager* gWlDataMgr = nullptr;
static uint32_t gWlDataMgrVersion = 0;
static wl_data_device* gWlDataDevice = nullptr;
static wp_cursor_shape_manager_v1* gCursorShapeMgr = nullptr;
static wp_cursor_shape_device_v1* gCursorShapeDev = nullptr;

static wl_cursor_theme* gCursorTheme = nullptr;
static int gCursorThemeScale = 0;
static wl_surface* gCursorSurface = nullptr;

static xkb_context* gXkbCtx = nullptr;
static xkb_keymap* gXkbKeymap = nullptr;
static xkb_state* gXkbState = nullptr;

static App* gWlApp = nullptr;
static Vec<WlOutputInfo*> gOutputs;
static Vec<WlOfferData*> gLiveOffers;
static Vec<WlActivationReq*> gPendingActivations;

static Window* gPointerWin = nullptr;
static Window* gMouseCaptureWin = nullptr;
static Window* gKeyboardWin = nullptr;
static float gPointerX = 0.f;
static float gPointerY = 0.f;
static uint32_t gPointerButtons = 0;
static uint32_t gSwallowedButtons = 0;
static uint32_t gLastPointerSerial = 0;
static uint32_t gLastInputSerial = 0;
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
static std::atomic<int> gActiveSendThreads{0};

static wl_data_offer* gDndOffer = nullptr;
static Window* gDndWin = nullptr;
static bool gDndHasUri = false;
static float gDndX = 0.f;
static float gDndY = 0.f;

struct AsyncDndRead {
    int fd = -1;
    wl_data_offer* offer = nullptr;
    Window* win = nullptr;
    float x = 0.f;
    float y = 0.f;
    double deadline = 0.0;
    StrBuilder buf;
};
static AsyncDndRead gAsyncDnd;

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
    b.win = nullptr;
}

static void OnBufferRelease(void* data, wl_buffer* buffer) {
    (void)buffer;
    auto* b = (WlShmBuf*)data;
    b->busy = false;
    if (b->win && b->win->plat && b->win->plat->deferredRedraw) {
        b->win->plat->deferredRedraw = false;
        b->win->dirty = true;
    }
}

static const wl_buffer_listener kBufferListener = {
    .release = OnBufferRelease,
};

static WlShmBuf* AcquireShmBuf(Window* win, int w, int h) {
    if (!win || !win->plat || !gWlShm || w <= 0 || h <= 0) return nullptr;
    PlatWindow* pw = win->plat;
    int idx = -1;
    // Prefer an idle buffer that already matches the requested dimensions.
    for (int i = 0; i < 3; i++) {
        if (!pw->bufs[i].busy && pw->bufs[i].buf && pw->bufs[i].w == w && pw->bufs[i].h == h) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        for (int i = 0; i < 3; i++) {
            if (!pw->bufs[i].busy) {
                idx = i;
                break;
            }
        }
    }
    if (idx < 0) {
        // All buffers are still owned by the compositor; never destroy a busy buffer.
        return nullptr;
    }
    WlShmBuf& b = pw->bufs[idx];
    if (b.buf && b.w == w && b.h == h && !b.busy) {
        b.win = win;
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
    b.win = win;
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
        if (win->plat->deferredRedraw) {
            win->plat->deferredRedraw = false;
            win->dirty = true;
        }
    }
}

static const wl_callback_listener kFrameListener = {
    .done = OnFrameDone,
};

static void Redraw(Window* win) {
    PlatWindow* pw = win->plat;
    if (!pw || !pw->surface || !pw->configured || !pw->visible) return;
    if (pw->pxW <= 0 || pw->pxH <= 0) return;

    WlShmBuf* b = AcquireShmBuf(win, pw->pxW, pw->pxH);
    if (!b || !b->cairo) {
        // Defer redraw until a buffer release or frame callback arrives so we
        // neither corrupt a busy buffer nor spin the event loop.
        win->dirty = false;
        pw->deferredRedraw = true;
        if (!pw->frameCb) {
            pw->frameCb = wl_surface_frame(pw->surface);
            if (pw->frameCb) {
                wl_callback_add_listener(pw->frameCb, &kFrameListener, win);
                wl_surface_commit(pw->surface);
                wl_display_flush(gWlDisplay);
            }
        }
        return;
    }
    pw->deferredRedraw = false;
    win->dirty = false;

    win->paint.dpi = 96 * pw->scale;
    cairo_surface_set_device_scale(b->cairo, (double)pw->scale, (double)pw->scale);
    WindowDrawFrame(win, b->cairo, pw->pxW, pw->pxH, (float)pw->dipW, (float)pw->dipH);
    if (!pw->alphaSurface && pw->opacityPercent < 100) {
        cairo_t* cr = cairo_create(b->cairo);
        if (cr) {
            cairo_set_operator(cr, CAIRO_OPERATOR_DEST_IN);
            cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, (double)pw->opacityPercent / 100.0);
            cairo_paint(cr);
            cairo_destroy(cr);
        }
    }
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

static int CursorBaseSize() {
    const char* env = getenv("XCURSOR_SIZE");
    if (env && env[0]) {
        int sz = atoi(env);
        if (sz >= 8 && sz <= 256) return sz;
    }
    return 24;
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
    int scale = (win && win->plat && win->plat->scale > 0) ? win->plat->scale : 1;
    if ((!gCursorTheme || gCursorThemeScale != scale) && gWlShm) {
        if (gCursorTheme) {
            wl_cursor_theme_destroy(gCursorTheme);
            gCursorTheme = nullptr;
        }
        const char* themeName = getenv("XCURSOR_THEME");
        if (themeName && !themeName[0]) themeName = nullptr;
        gCursorTheme = wl_cursor_theme_load(themeName, CursorBaseSize() * scale, gWlShm);
        gCursorThemeScale = gCursorTheme ? scale : 0;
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
            int curScale = gCursorThemeScale > 0 ? gCursorThemeScale : 1;
            wl_surface_set_buffer_scale(gCursorSurface, curScale);
            wl_pointer_set_cursor(gWlPointer, gLastPointerSerial, gCursorSurface,
                                  (int32_t)img->hotspot_x / curScale,
                                  (int32_t)img->hotspot_y / curScale);
            wl_surface_attach(gCursorSurface, buf, 0, 0);
            wl_surface_damage_buffer(gCursorSurface, 0, 0, (int32_t)img->width, (int32_t)img->height);
            wl_surface_commit(gCursorSurface);
        }
    }
}

// ─── Client-side window chrome helpers ───────────────────────────────────

static bool ClientDecorated(Window* win) {
    if (!win || !win->plat) return false;
    if (win->opts.frameless || win->opts.kind == WindowKind::PopUp) return false;
    if (win->opts.clientTitleBar || win->opts.borderless) return true;
    if (win->plat->decoration && !win->plat->decoConfigured) return false;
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

static void CancelAsyncDnd();

static void DestroyPlatWindow(Window* win) {
    if (!win || !win->plat) return;
    PlatWindow* pw = win->plat;
    WindowModalRelease(win);
    pw->accessibilityFocused = false;
    AccessibilityLinuxFocusChanged(win);
    AccessibilityLinuxForgetWindow(win);
    for (WlActivationReq* req : gPendingActivations) {
        if (req && req->targetWin == win) req->targetWin = nullptr;
    }
    if (gPointerWin == win) {
        gPointerWin = nullptr;
        gPointerButtons = 0;
        gSwallowedButtons = 0;
    }
    if (gMouseCaptureWin == win) gMouseCaptureWin = nullptr;
    if (gKeyboardWin == win) {
        gKeyboardWin = nullptr;
        gRepeatKey = 0;
    }
    if (gDndWin == win) gDndWin = nullptr;
    if (gAsyncDnd.win == win) CancelAsyncDnd();
    if (pw->frameCb) {
        wl_callback_destroy(pw->frameCb);
        pw->frameCb = nullptr;
    }
    for (int i = 0; i < 3; i++) {
        DestroyShmBuf(pw->bufs[i]);
    }
    VecReset(pw->outputs);
    if (pw->alphaSurface) {
        wp_alpha_modifier_surface_v1_destroy(pw->alphaSurface);
        pw->alphaSurface = nullptr;
    }
    if (pw->xdgDialog) {
        xdg_dialog_v1_destroy(pw->xdgDialog);
        pw->xdgDialog = nullptr;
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

    bool wasMax = win->maximized;
    bool wasFull = win->fullScreen;
    bool wasTiled = win->tiling.IsTiled();
    bool isMax = pw->pendingMax;
    bool isFull = pw->pendingFull;
    bool isTiled = pw->pendingTiling.IsTiled();

    bool wasNormal = !wasMax && !wasFull && !wasTiled;
    bool isNormal = !isMax && !isFull && !isTiled;

    if (wasNormal && !isNormal && pw->dipW > 0 && pw->dipH > 0) {
        pw->savedNormalW = pw->dipW;
        pw->savedNormalH = pw->dipH;
    }

    int targetW = pw->dipW;
    int targetH = pw->dipH;
    if (pw->pendingW > 0) {
        targetW = pw->pendingW;
    } else if (!wasNormal && isNormal && pw->savedNormalW > 0) {
        targetW = pw->savedNormalW;
    }
    if (pw->pendingH > 0) {
        targetH = pw->pendingH;
    } else if (!wasNormal && isNormal && pw->savedNormalH > 0) {
        targetH = pw->savedNormalH;
    }
    pw->pendingW = 0;
    pw->pendingH = 0;

    bool sizeChanged = false;
    if (targetW > 0 && targetH > 0 && (pw->dipW != targetW || pw->dipH != targetH)) {
        pw->dipW = targetW;
        pw->dipH = targetH;
        pw->pxW = pw->dipW * pw->scale;
        pw->pxH = pw->dipH * pw->scale;
        sizeChanged = true;
    }
    if (isNormal && pw->dipW > 0 && pw->dipH > 0) {
        pw->savedNormalW = pw->dipW;
        pw->savedNormalH = pw->dipH;
    }
    if (pw->xdgSurface && pw->dipW > 0 && pw->dipH > 0) {
        xdg_surface_set_window_geometry(pw->xdgSurface, 0, 0, pw->dipW, pw->dipH);
    }

    win->maximized = isMax;
    win->fullScreen = isFull;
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
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    ScreenBounds parentBounds =
        (win->opts.parent && win->opts.parent->plat) ? WindowContentBounds(win->opts.parent) : ScreenBounds{};
    win->plat->posX = parentBounds.x + x;
    win->plat->posY = parentBounds.y + y;
    win->plat->pendingW = width;
    win->plat->pendingH = height;
}

static void OnXdgPopupDone(void* data, xdg_popup* popup) {
    (void)popup;
    auto* win = (Window*)data;
    if (win) DestroyPlatWindow(win);
}

static void OnXdgPopupRepositioned(void* data, xdg_popup* popup, uint32_t token) {
    (void)data;
    (void)popup;
    (void)token;
}

static const xdg_popup_listener kXdgPopupListener = {
    .configure = OnXdgPopupConfigure,
    .popup_done = OnXdgPopupDone,
    .repositioned = OnXdgPopupRepositioned,
};

static void OnDecoConfigure(void* data, zxdg_toplevel_decoration_v1* deco, uint32_t mode) {
    (void)deco;
    auto* win = (Window*)data;
    if (!win || !win->plat) return;
    win->plat->decoConfigured = true;
    bool srv = (mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    if (win->plat->serverDecorated != srv) {
        win->plat->serverDecorated = srv;
        win->dirty = true;
    }
}

static const zxdg_toplevel_decoration_v1_listener kDecoListener = {
    .configure = OnDecoConfigure,
};

// ─── Output tracking & Surface scale ─────────────────────────────────────

static WlOutputInfo* FindOutputInfo(wl_output* out) {
    if (!out) return nullptr;
    for (int i = 0; i < len(gOutputs); i++) {
        if (gOutputs[i] && gOutputs[i]->output == out) return gOutputs[i];
    }
    return nullptr;
}

static void OutputLogicalSize(const WlOutputInfo* info, int* outW, int* outH) {
    int s = (info && info->scale > 0) ? info->scale : 1;
    int pw = info ? info->w : 1920;
    int ph = info ? info->h : 1080;
    if (info && (info->transform == WL_OUTPUT_TRANSFORM_90 ||
                 info->transform == WL_OUTPUT_TRANSFORM_270 ||
                 info->transform == WL_OUTPUT_TRANSFORM_FLIPPED_90 ||
                 info->transform == WL_OUTPUT_TRANSFORM_FLIPPED_270)) {
        int tmp = pw;
        pw = ph;
        ph = tmp;
    }
    *outW = pw > 0 ? std::max(1, (pw + s - 1) / s) : 1920;
    *outH = ph > 0 ? std::max(1, (ph + s - 1) / s) : 1080;
}

static WlOutputInfo* PrimaryOutputForWindow(Window* win) {
    if (win && win->plat) {
        for (int i = len(win->plat->outputs) - 1; i >= 0; i--) {
            if (WlOutputInfo* info = FindOutputInfo(win->plat->outputs[i])) {
                return info;
            }
        }
    }
    return len(gOutputs) > 0 ? gOutputs[0] : nullptr;
}

static void UpdateWindowOutputMetrics(Window* win) {
    if (!win || !win->plat) return;
    PlatWindow* pw = win->plat;
    int maxScale = 0;
    for (int i = 0; i < len(pw->outputs); i++) {
        if (WlOutputInfo* info = FindOutputInfo(pw->outputs[i])) {
            int s = info->scale > 0 ? info->scale : 1;
            if (s > maxScale) maxScale = s;
        }
    }
    WlOutputInfo* primary = PrimaryOutputForWindow(win);
    if (maxScale <= 0) {
        maxScale = (primary && primary->scale > 0) ? primary->scale : 1;
    }
    if (primary && primary->refreshMHz > 0) {
        pw->framePeriod = 1000.0 / (double)primary->refreshMHz;
    }
    if (pw->scale != maxScale) {
        pw->scale = maxScale;
        pw->pxW = pw->dipW * maxScale;
        pw->pxH = pw->dipH * maxScale;
        win->dirty = true;
        if (gPointerWin == win) {
            int edge = pw->edge;
            pw->edge = -2;
            SetEdgeCursor(win, edge);
        }
    }
}

static void OnSurfaceEnter(void* data, wl_surface* surf, wl_output* out) {
    (void)surf;
    auto* win = (Window*)data;
    if (!win || !win->plat || !out) return;
    if (!VecContains(win->plat->outputs, out)) {
        VecAppend(win->plat->outputs, out);
    }
    UpdateWindowOutputMetrics(win);
}

static void OnSurfaceLeave(void* data, wl_surface* surf, wl_output* out) {
    (void)surf;
    auto* win = (Window*)data;
    if (!win || !win->plat || !out) return;
    VecRemove(win->plat->outputs, out);
    UpdateWindowOutputMetrics(win);
}

static const wl_surface_listener kSurfaceListener = {
    .enter = OnSurfaceEnter,
    .leave = OnSurfaceLeave,
};

// ─── Pointer & Keyboard ──────────────────────────────────────────────────

static Window* ModalChildOf(Window* win) {
    if (!win || !gWlApp) return nullptr;
    for (int i = len(gWlApp->windows) - 1; i >= 0; i--) {
        Window* w = gWlApp->windows[i];
        if (w && w->modalParent == win && w->plat && w->plat->visible) {
            return w;
        }
    }
    return nullptr;
}

static void OnPointerEnter(void* data, wl_pointer* ptr, uint32_t serial, wl_surface* surf,
                           wl_fixed_t sx, wl_fixed_t sy) {
    (void)data;
    (void)ptr;
    gLastPointerSerial = serial;
    gLastSerial = serial;
    gPointerWin = FindWlWindow(surf);
    gPointerX = (float)wl_fixed_to_double(sx);
    gPointerY = (float)wl_fixed_to_double(sy);
    if (!gMouseCaptureWin) {
        gPointerButtons = 0;
        gSwallowedButtons = 0;
    }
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
    if (gMouseCaptureWin != win) {
        gPointerButtons = 0;
        gSwallowedButtons = 0;
    } else if (gPointerButtons == 0) {
        gMouseCaptureWin = nullptr;
    }
}

static void OnPointerMotion(void* data, wl_pointer* ptr, uint32_t time, wl_fixed_t sx,
                            wl_fixed_t sy) {
    (void)data;
    (void)ptr;
    (void)time;
    gPointerX = (float)wl_fixed_to_double(sx);
    gPointerY = (float)wl_fixed_to_double(sy);
    Window* win = gPointerWin ? gPointerWin : gMouseCaptureWin;
    if (!win) return;
    if (!WindowIsEnabled(win)) return;
    MouseButton held = MouseButton::Left;
    if (gPointerButtons & 2) held = MouseButton::Right;
    else if (gPointerButtons & 4) held = MouseButton::Middle;
    PlatformInput in =
        InputMouseMove(gPointerX, gPointerY, gPointerButtons != 0, held, CurrentMods());
    WindowDispatchInput(win, &in);
    if (win == gPointerWin) {
        SetEdgeCursor(win, ResizeEdge(win, gPointerX, gPointerY));
    }
}

static void OnPointerButton(void* data, wl_pointer* ptr, uint32_t serial, uint32_t time,
                            uint32_t button, uint32_t state) {
    (void)data;
    (void)ptr;
    (void)time;
    gLastPointerSerial = serial;
    gLastInputSerial = serial;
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

    Window* win = gPointerWin ? gPointerWin : gMouseCaptureWin;
    if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
        gPointerButtons &= ~mask;
        if (gPointerButtons == 0 && !gPointerWin) {
            gMouseCaptureWin = nullptr;
        }
        if (gSwallowedButtons & mask) {
            gSwallowedButtons &= ~mask;
            return;
        }
        if (!win) return;
        if (!WindowIsEnabled(win)) return;
        PlatformInput in =
            InputMouseUp(mb, gPointerX, gPointerY, CurrentMods(), WindowCurrentClickCount(win));
        WindowDispatchInput(win, &in);
        return;
    }

    if (!win) return;
    if (!WindowIsEnabled(win)) {
        gSwallowedButtons |= mask;
        if (Window* modal = ModalChildOf(win)) {
            AppActivate(modal);
        }
        return;
    }

    Modifiers mods = CurrentMods();
    if (mb == MouseButton::Right &&
        WindowChromeHit(win, gPointerX, gPointerY) == ClickWinCaption &&
        win->plat && win->plat->xdgToplevel && gWlSeat) {
        gSwallowedButtons |= mask;
        gPointerButtons &= ~mask;
        xdg_toplevel_show_window_menu(win->plat->xdgToplevel, gWlSeat, serial,
                                      (int32_t)gPointerX, (int32_t)gPointerY);
        return;
    }
    int clicks = WindowClickCount(win, gPointerX, gPointerY, mb);
    if (mb == MouseButton::Left) {
        int edge = ResizeEdge(win, gPointerX, gPointerY);
        if (edge >= 0 && win->plat && win->plat->xdgToplevel && gWlSeat) {
            gSwallowedButtons |= mask;
            gPointerButtons &= ~mask;
            WindowCancelPointerGesture(win);
            xdg_toplevel_resize(win->plat->xdgToplevel, gWlSeat, serial,
                                XdgEdgeFromDir(edge));
            return;
        }
        int chrome = WindowChromeHit(win, gPointerX, gPointerY);
        if (chrome == ClickWinMin) {
            gSwallowedButtons |= mask;
            gPointerButtons &= ~mask;
            AppMinimize(win);
            return;
        }
        if (chrome == ClickWinMax) {
            gSwallowedButtons |= mask;
            gPointerButtons &= ~mask;
            AppToggleMaximize(win);
            return;
        }
        if (chrome == ClickWinClose) {
            gSwallowedButtons |= mask;
            gPointerButtons &= ~mask;
            AppClose(win);
            return;
        }
        if (chrome == ClickWinCaption) {
            gSwallowedButtons |= mask;
            gPointerButtons &= ~mask;
            if (clicks == 2) {
                AppToggleMaximize(win);
            } else if (win->plat && win->plat->xdgToplevel && gWlSeat) {
                WindowCancelPointerGesture(win);
                xdg_toplevel_move(win->plat->xdgToplevel, gWlSeat, serial);
            }
            return;
        }
    }
    gPointerButtons |= mask;
    PlatformInput in = InputMouseDown(mb, gPointerX, gPointerY, mods, clicks, false);
    WindowDispatchInput(win, &in);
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
    gLastInputSerial = serial;
    gLastSerial = serial;
    if (!gKeyboardWin) return;
    bool down = (state == WL_KEYBOARD_KEY_STATE_PRESSED);
    if (!WindowIsEnabled(gKeyboardWin)) {
        if (down) {
            if (Window* modal = ModalChildOf(gKeyboardWin)) {
                AppActivate(modal);
            }
        }
        return;
    }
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

static void DestroyOfferData(wl_data_offer* offer) {
    if (!offer) return;
    auto* od = (WlOfferData*)wl_data_offer_get_user_data(offer);
    if (od) {
        VecRemove(gLiveOffers, od);
        for (int i = 0; i < len(od->mimes); i++) StrFree(od->mimes[i]);
        VecReset(od->mimes);
        delete od;
    }
    wl_data_offer_set_user_data(offer, nullptr);
    wl_data_offer_destroy(offer);
}

static void DestroyAllOffers() {
    while (len(gLiveOffers) > 0) {
        WlOfferData* od = gLiveOffers[len(gLiveOffers) - 1];
        wl_data_offer* offer = od ? od->offer : nullptr;
        if (offer) {
            DestroyOfferData(offer);
        } else {
            VecPop(gLiveOffers);
            delete od;
        }
    }
    gSelectionOffer = nullptr;
    gDndOffer = nullptr;
    gDndHasUri = false;
}

static void CancelAsyncDnd() {
    if (gAsyncDnd.fd >= 0) {
        close(gAsyncDnd.fd);
        gAsyncDnd.fd = -1;
    }
    if (gAsyncDnd.offer) {
        DestroyOfferData(gAsyncDnd.offer);
        gAsyncDnd.offer = nullptr;
    }
    gAsyncDnd.win = nullptr;
    gAsyncDnd.deadline = 0.0;
    VecClear(gAsyncDnd.buf);
}

static void OnDataOfferMime(void* data, wl_data_offer* offer, const char* mime) {
    auto* od = (WlOfferData*)data;
    if (!od || !mime) return;
    Str m(mime);
    bool dup = false;
    for (int i = 0; i < len(od->mimes); i++) {
        if (StrEq(od->mimes[i], m)) {
            dup = true;
            break;
        }
    }
    if (!dup) {
        VecAppend(od->mimes, StrDup(m));
    }
    if (strcmp(mime, "text/uri-list") == 0) {
        od->hasUriList = true;
        if (offer == gDndOffer) gDndHasUri = true;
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
    if (!offer) return;
    auto* od = new WlOfferData();
    od->offer = offer;
    VecAppend(gLiveOffers, od);
    wl_data_offer_add_listener(offer, &kDataOfferListener, od);
}

static Str ReadOfferFd(wl_data_offer* offer, const char* mime) {
    if (!offer || !gWlDisplay) return {};
    int fds[2];
    if (pipe(fds) != 0) return {};
    wl_data_offer_receive(offer, mime, fds[1]);
    wl_display_flush(gWlDisplay);
    close(fds[1]);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);

    constexpr double kInitialTimeoutS = 0.5;
    constexpr double kIdleTimeoutS = 2.5;
    constexpr double kTotalTimeoutS = 5.0;
    constexpr int kMaxBytes = 64 * 1024 * 1024;

    double start = TimeNow();
    double hardDeadline = start + kTotalTimeoutS;
    double idleDeadline = start + kInitialTimeoutS;

    StrBuilder sb;
    char buf[8192];
    bool eof = false;
    bool failed = false;

    while (!eof && !failed) {
        double now = TimeNow();
        double limit = std::min(hardDeadline, idleDeadline);
        if (now >= limit) {
            failed = true;
            break;
        }
        int waitMs = std::max(1, (int)((limit - now) * 1000.0));
        struct pollfd pfd = {fds[0], POLLIN, 0};
        int pr = poll(&pfd, 1, waitMs);
        if (pr < 0) {
            if (errno == EINTR) continue;
            failed = true;
            break;
        }
        if (pr == 0) {
            failed = true;
            break;
        }
        for (;;) {
            ssize_t n = read(fds[0], buf, sizeof(buf));
            if (n > 0) {
                if (len(sb) + n > kMaxBytes) {
                    failed = true;
                    break;
                }
                sb.Append(Str(buf, (int)n));
                idleDeadline = TimeNow() + kIdleTimeoutS;
            } else if (n == 0) {
                eof = true;
                break;
            } else if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            } else {
                failed = true;
                break;
            }
        }
        if (!eof && !failed && (pfd.revents & (POLLERR | POLLNVAL))) {
            failed = true;
            break;
        }
    }
    close(fds[0]);
    if (!eof || failed) {
        return {};
    }
    return StrDup(Str(sb.els, len(sb)));
}

static void PumpAsyncDnd() {
    if (gAsyncDnd.fd < 0) return;
    constexpr int kMaxDndBytes = 4 * 1024 * 1024;
    char buf[4096];
    bool eof = false;
    bool failed = false;

    for (;;) {
        ssize_t n = read(gAsyncDnd.fd, buf, sizeof(buf));
        if (n > 0) {
            if (len(gAsyncDnd.buf) + n > kMaxDndBytes) {
                failed = true;
                break;
            }
            gAsyncDnd.buf.Append(Str(buf, (int)n));
            gAsyncDnd.deadline = TimeNow() + 2.5;
        } else if (n == 0) {
            eof = true;
            break;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        } else {
            failed = true;
            break;
        }
    }

    if (!eof && !failed && TimeNow() >= gAsyncDnd.deadline) {
        failed = true;
    }
    if (!eof && !failed) return;

    Window* target = gAsyncDnd.win;
    bool targetAlive = target && gWlApp && VecContains(gWlApp->windows, target) && target->plat;
    if (eof && !failed && targetAlive && len(gAsyncDnd.buf) > 0) {
        Str raw(gAsyncDnd.buf.els, len(gAsyncDnd.buf));
        Arena* scratch = ArenaNew();
        Str list = FileUriListToPaths(scratch, raw);
        Str owned = len(list) > 0 ? StrDup(list) : Str{};
        if (len(owned) > 0) {
            PlatformInput enterIn =
                InputFileDrop(FileDropPhase::Entered, gAsyncDnd.x, gAsyncDnd.y, owned);
            WindowDispatchInput(target, &enterIn);
            if (gWlApp && VecContains(gWlApp->windows, target) && target->plat) {
                PlatformInput dropIn =
                    InputFileDrop(FileDropPhase::Submit, gAsyncDnd.x, gAsyncDnd.y, {});
                WindowDispatchInput(target, &dropIn);
            }
        }
        StrFree(owned);
        ArenaDelete(scratch);
    }
    if (gAsyncDnd.offer && gWlDataMgrVersion >= 3 && eof && !failed) {
        wl_data_offer_finish(gAsyncDnd.offer);
        wl_display_flush(gWlDisplay);
    }
    CancelAsyncDnd();
}

static void OnDataDeviceEnter(void* data, wl_data_device* dev, uint32_t serial, wl_surface* surf,
                              wl_fixed_t x, wl_fixed_t y, wl_data_offer* offer) {
    (void)data;
    (void)dev;
    if (gDndOffer && gDndOffer != offer) {
        DestroyOfferData(gDndOffer);
    }
    gDndOffer = offer;
    gDndWin = FindWlWindow(surf);
    gDndX = (float)wl_fixed_to_double(x);
    gDndY = (float)wl_fixed_to_double(y);
    auto* od = offer ? (WlOfferData*)wl_data_offer_get_user_data(offer) : nullptr;
    gDndHasUri = od ? od->hasUriList : false;
    if (offer) {
        wl_data_offer_accept(offer, serial, gDndHasUri ? "text/uri-list" : nullptr);
        if (gWlDataMgrVersion >= 3) {
            uint32_t act = gDndHasUri ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY
                                      : WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
            wl_data_offer_set_actions(offer, act, act);
        }
    }
}

static void OnDataDeviceLeave(void* data, wl_data_device* dev) {
    (void)data;
    (void)dev;
    if (gDndWin) {
        PlatformInput in = InputFileDrop(FileDropPhase::Exited, gDndX, gDndY, {});
        WindowDispatchInput(gDndWin, &in);
    }
    if (gDndOffer) {
        DestroyOfferData(gDndOffer);
        gDndOffer = nullptr;
    }
    gDndWin = nullptr;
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
    if (gDndWin && gDndOffer && gDndHasUri && gWlDisplay) {
        int fds[2];
        if (pipe(fds) == 0) {
            CancelAsyncDnd();
            wl_data_offer_receive(gDndOffer, "text/uri-list", fds[1]);
            wl_display_flush(gWlDisplay);
            close(fds[1]);
            fcntl(fds[0], F_SETFL, O_NONBLOCK);
            gAsyncDnd.fd = fds[0];
            gAsyncDnd.offer = gDndOffer;
            gAsyncDnd.win = gDndWin;
            gAsyncDnd.x = gDndX;
            gAsyncDnd.y = gDndY;
            gAsyncDnd.deadline = TimeNow() + 5.0;
            gDndOffer = nullptr;
            gDndWin = nullptr;
            gDndHasUri = false;
            return;
        }
    }
    if (gDndOffer) {
        DestroyOfferData(gDndOffer);
        gDndOffer = nullptr;
    }
    gDndWin = nullptr;
    gDndHasUri = false;
}

static void OnDataDeviceSelection(void* data, wl_data_device* dev, wl_data_offer* offer) {
    (void)data;
    (void)dev;
    if (gSelectionOffer && gSelectionOffer != offer) {
        DestroyOfferData(gSelectionOffer);
    }
    gSelectionOffer = offer;
}

static const wl_data_device_listener kDataDeviceListener = {
    .data_offer = OnDataDeviceOffer,
    .enter = OnDataDeviceEnter,
    .leave = OnDataDeviceLeave,
    .motion = OnDataDeviceMotion,
    .drop = OnDataDeviceDrop,
    .selection = OnDataDeviceSelection,
};

struct ClipboardSendJob {
    int fd = -1;
    char* data = nullptr;
    size_t size = 0;
};

static void* ClipboardSendThread(void* arg) {
    auto* job = (ClipboardSendJob*)arg;
    sigset_t pipeSig;
    sigemptyset(&pipeSig);
    sigaddset(&pipeSig, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipeSig, nullptr);

    fcntl(job->fd, F_SETFL, O_NONBLOCK);
    size_t written = 0;
    while (written < job->size) {
        struct pollfd pfd = {job->fd, POLLOUT, 0};
        int pr = poll(&pfd, 1, 5000);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            break;
        }
        ssize_t n = write(job->fd, job->data + written, job->size - written);
        if (n > 0) {
            written += (size_t)n;
        } else if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        } else {
            break;
        }
    }
    close(job->fd);
    free(job->data);
    delete job;
    gActiveSendThreads.fetch_sub(1, std::memory_order_relaxed);
    return nullptr;
}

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
    if (!payload.s || len(payload) <= 0) {
        close(fd);
        return;
    }
    if (gActiveSendThreads.fetch_add(1, std::memory_order_relaxed) >= 16) {
        gActiveSendThreads.fetch_sub(1, std::memory_order_relaxed);
        close(fd);
        return;
    }
    auto* job = new ClipboardSendJob();
    job->fd = fd;
    job->size = (size_t)len(payload);
    job->data = (char*)malloc(job->size);
    if (!job->data) {
        gActiveSendThreads.fetch_sub(1, std::memory_order_relaxed);
        close(fd);
        delete job;
        return;
    }
    memcpy(job->data, payload.s, job->size);
    pthread_t th;
    if (pthread_create(&th, nullptr, ClipboardSendThread, job) == 0) {
        pthread_detach(th);
    } else {
        gActiveSendThreads.fetch_sub(1, std::memory_order_relaxed);
        close(fd);
        free(job->data);
        delete job;
    }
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
    if (!gSelectionOffer || !mime) return false;
    auto* od = (WlOfferData*)wl_data_offer_get_user_data(gSelectionOffer);
    if (!od) return false;
    for (int i = 0; i < len(od->mimes); i++) {
        if (StrEq(od->mimes[i], mime)) return true;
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
    auto* info = (WlOutputInfo*)data;
    if (!info) return;
    info->x = x;
    info->y = y;
    info->transform = transform;
}

static void OnOutputMode(void* data, wl_output* out, uint32_t flags, int32_t w, int32_t h,
                         int32_t refresh) {
    (void)out;
    auto* info = (WlOutputInfo*)data;
    if (!info) return;
    if (flags & WL_OUTPUT_MODE_CURRENT) {
        info->w = w;
        info->h = h;
        if (refresh > 0) info->refreshMHz = refresh;
    }
}

static void OnOutputDone(void* data, wl_output* out) {
    (void)data;
    if (!gWlApp) return;
    for (Window* w : gWlApp->windows) {
        if (!w || !w->plat) continue;
        if (VecContains(w->plat->outputs, out) || len(w->plat->outputs) == 0) {
            UpdateWindowOutputMetrics(w);
        }
    }
}

static void OnOutputScale(void* data, wl_output* out, int32_t factor) {
    (void)out;
    auto* info = (WlOutputInfo*)data;
    if (!info) return;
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
        gXdgWmBaseVersion = v;
        gXdgWmBase = (xdg_wm_base*)wl_registry_bind(reg, name, &xdg_wm_base_interface, v);
        xdg_wm_base_add_listener(gXdgWmBase, &kXdgWmBaseListener, nullptr);
    } else if (strcmp(iface, zxdg_decoration_manager_v1_interface.name) == 0) {
        gXdgDecoMgr = (zxdg_decoration_manager_v1*)wl_registry_bind(
            reg, name, &zxdg_decoration_manager_v1_interface, 1);
    } else if (strcmp(iface, xdg_activation_v1_interface.name) == 0) {
        gXdgActivation =
            (xdg_activation_v1*)wl_registry_bind(reg, name, &xdg_activation_v1_interface, 1);
    } else if (strcmp(iface, xdg_wm_dialog_v1_interface.name) == 0) {
        gXdgDialogWm =
            (xdg_wm_dialog_v1*)wl_registry_bind(reg, name, &xdg_wm_dialog_v1_interface, 1);
    } else if (strcmp(iface, wp_alpha_modifier_v1_interface.name) == 0) {
        gAlphaModifierMgr = (wp_alpha_modifier_v1*)wl_registry_bind(
            reg, name, &wp_alpha_modifier_v1_interface, 1);
    } else if (strcmp(iface, wl_seat_interface.name) == 0) {
        uint32_t v = version < 5 ? version : 5;
        gWlSeat = (wl_seat*)wl_registry_bind(reg, name, &wl_seat_interface, v);
        wl_seat_add_listener(gWlSeat, &kSeatListener, nullptr);
    } else if (strcmp(iface, wl_data_device_manager_interface.name) == 0) {
        uint32_t v = version < 3 ? version : 3;
        gWlDataMgrVersion = v;
        gWlDataMgr = (wl_data_device_manager*)wl_registry_bind(
            reg, name, &wl_data_device_manager_interface, v);
    } else if (strcmp(iface, wp_cursor_shape_manager_v1_interface.name) == 0) {
        gCursorShapeMgr = (wp_cursor_shape_manager_v1*)wl_registry_bind(
            reg, name, &wp_cursor_shape_manager_v1_interface, 1);
    } else if (strcmp(iface, wl_output_interface.name) == 0) {
        uint32_t v = version < 3 ? version : 3;
        auto* info = new WlOutputInfo();
        info->name = name;
        info->output = (wl_output*)wl_registry_bind(reg, name, &wl_output_interface, v);
        VecAppend(gOutputs, info);
        wl_output_add_listener(info->output, &kOutputListener, info);
    }
}

static void OnRegistryGlobalRemove(void* data, wl_registry* reg, uint32_t name) {
    (void)data;
    (void)reg;
    for (int i = 0; i < len(gOutputs); i++) {
        if (gOutputs[i] && gOutputs[i]->name == name) {
            WlOutputInfo* info = gOutputs[i];
            wl_output* removedOut = info->output;
            gOutputs[i] = gOutputs[len(gOutputs) - 1];
            VecPop(gOutputs);
            if (gWlApp) {
                for (Window* w : gWlApp->windows) {
                    if (w && w->plat) {
                        VecRemove(w->plat->outputs, removedOut);
                    }
                }
            }
            if (removedOut) wl_output_destroy(removedOut);
            delete info;
            if (gWlApp) {
                for (Window* w : gWlApp->windows) {
                    if (w && w->plat) {
                        UpdateWindowOutputMetrics(w);
                    }
                }
            }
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
    WlOutputInfo* out = PrimaryOutputForWindow(win);
    return out ? (uint64_t)out->name : 0;
}

double PlatDisplayRefreshPeriod(uint64_t display) {
    for (int i = 0; i < len(gOutputs); i++) {
        if (gOutputs[i] && (uint64_t)gOutputs[i]->name == display && gOutputs[i]->refreshMHz > 0) {
            return 1000.0 / (double)gOutputs[i]->refreshMHz;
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
    root.bounds = {0, 0, (float)win->plat->dipW, (float)win->plat->dipH};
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
    if (!win || !win->plat) return {0, 0};
    return {(float)win->plat->posX, (float)win->plat->posY};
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
    Str value = StrDup(url);
    if (value.s) {
        XdgOpen(value.s);
        StrFree(value);
    }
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
    Str chosenFilterName = {};
    Vec<Str> chosenFilterPats;
};

static void FreePortalResponseState(PortalResponseState& st) {
    StrFree(st.chosenFilterName);
    st.chosenFilterName = {};
    for (int i = 0; i < len(st.chosenFilterPats); i++) StrFree(st.chosenFilterPats[i]);
    VecReset(st.chosenFilterPats);
}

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
        GVariant* cf =
            g_variant_lookup_value(results, "current_filter", G_VARIANT_TYPE("(sa(us))"));
        if (cf) {
            const gchar* cfName = nullptr;
            GVariant* cfPats = nullptr;
            g_variant_get(cf, "(&s@a(us))", &cfName, &cfPats);
            if (cfName) {
                StrFree(st->chosenFilterName);
                st->chosenFilterName = StrDup(Str(cfName));
            }
            if (cfPats) {
                GVariantIter piter;
                guint32 kind = 0;
                const gchar* pat = nullptr;
                g_variant_iter_init(&piter, cfPats);
                while (g_variant_iter_next(&piter, "(u&s)", &kind, &pat)) {
                    (void)kind;
                    if (pat && pat[0]) {
                        VecAppend(st->chosenFilterPats, StrDup(Str(pat)));
                    }
                }
                g_variant_unref(cfPats);
            }
            g_variant_unref(cf);
        }
    }
    if (results) g_variant_unref(results);
    st->done = true;
}

static GVariant* BuildPortalFilter(const PathFilter& f) {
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
    return g_variant_new("(s@a(us))", name.s, g_variant_builder_end(&pats));
}

static GVariant* BuildPortalFilters(const PathFilters& filters) {
    if (filters.count <= 0) return nullptr;
    GVariantBuilder list;
    g_variant_builder_init(&list, G_VARIANT_TYPE("a(sa(us))"));
    for (int32_t i = 0; i < filters.count; i++) {
        const PathFilter& f = filters.items[DialogFilterAt(filters, i)];
        g_variant_builder_add_value(&list, BuildPortalFilter(f));
    }
    return g_variant_builder_end(&list);
}

static bool FilterPatternsEqual(const PathFilter& f, const Vec<Str>& gotPats) {
    int start = 0;
    int idx = 0;
    int nFound = 0;
    for (int j = 0; j <= len(f.patterns); j++) {
        if (j < len(f.patterns) && f.patterns.s[j] != ';' && f.patterns.s[j] != ' ') continue;
        if (j > start) {
            Str pat(f.patterns.s + start, j - start);
            if (idx >= len(gotPats) || !StrEq(gotPats[idx], pat)) return false;
            idx++;
            nFound++;
        }
        start = j + 1;
    }
    if (nFound == 0) {
        return len(gotPats) == 1 && StrEq(gotPats[0], "*");
    }
    return idx == len(gotPats);
}

static bool PathMatchesFilterPattern(Str filename, Str pat, bool allowWildcardAll) {
    if (len(pat) == 0) return false;
    if (StrEq(pat, "*") || StrEq(pat, "*.*")) return allowWildcardAll;
    if (pat.s[0] == '*' && len(pat) > 1) {
        Str suffix(pat.s + 1, len(pat) - 1);
        if (len(filename) >= len(suffix)) {
            Str tail(filename.s + len(filename) - len(suffix), len(suffix));
            return StrEqI(tail, suffix);
        }
    }
    return false;
}

static int32_t MatchPortalChosenFilter(const PathFilters& filters, Str cfName,
                                       const Vec<Str>& cfPats, Str paths) {
    if (filters.count <= 0 || !filters.items) return -1;
    if (len(cfName) > 0) {
        for (int32_t i = 0; i < filters.count; i++) {
            const PathFilter& f = filters.items[i];
            Str fname = len(f.name) > 0 ? f.name : StrL("All files");
            if (StrEq(fname, cfName) && FilterPatternsEqual(f, cfPats)) {
                return i;
            }
        }
        for (int32_t i = 0; i < filters.count; i++) {
            const PathFilter& f = filters.items[i];
            Str fname = len(f.name) > 0 ? f.name : StrL("All files");
            if (StrEq(fname, cfName)) {
                return i;
            }
        }
    }
    // Fallback if portal omitted current_filter: match first selected path's extension.
    if (len(paths) > 0) {
        Str first = paths;
        for (int k = 0; k < len(paths); k++) {
            if (paths.s[k] == '\n') {
                first = Str(paths.s, k);
                break;
            }
        }
        for (int pass = 0; pass < 2; pass++) {
            bool allowAll = (pass == 1);
            for (int32_t i = 0; i < filters.count; i++) {
                const PathFilter& f = filters.items[i];
                int start = 0;
                for (int j = 0; j <= len(f.patterns); j++) {
                    if (j < len(f.patterns) && f.patterns.s[j] != ';' && f.patterns.s[j] != ' ') {
                        continue;
                    }
                    if (j > start) {
                        Str pat(f.patterns.s + start, j - start);
                        if (PathMatchesFilterPattern(first, pat, allowAll)) {
                            return i;
                        }
                    }
                    start = j + 1;
                }
            }
        }
    }
    return -1;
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
    if (!dirsOnly && filters.count > 0) {
        if (GVariant* pf = BuildPortalFilters(filters)) {
            g_variant_builder_add(&optsBuilder, "{sv}", "filters", pf);
        }
        const PathFilter& initFilter = filters.items[DialogFilterAt(filters, 0)];
        g_variant_builder_add(&optsBuilder, "{sv}", "current_filter",
                              BuildPortalFilter(initFilter));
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
        FreePortalResponseState(state);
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
            if (wl_display_get_error(gWlDisplay) != 0) break;
            if (wl_display_prepare_read(gWlDisplay) == 0) {
                if (wl_display_flush(gWlDisplay) < 0 && errno != EAGAIN) {
                    wl_display_cancel_read(gWlDisplay);
                    break;
                }
                struct pollfd pfd = {wlFd, POLLIN, 0};
                int pr = poll(&pfd, 1, 20);
                if (pr > 0 && (pfd.revents & POLLIN)) {
                    if (wl_display_read_events(gWlDisplay) < 0) break;
                } else if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
                    wl_display_cancel_read(gWlDisplay);
                    break;
                } else {
                    wl_display_cancel_read(gWlDisplay);
                }
            }
            if (wl_display_dispatch_pending(gWlDisplay) < 0) break;
        } else {
            g_main_context_iteration(nullptr, TRUE);
        }
    }

    g_dbus_connection_signal_unsubscribe(bus, subId);
    g_object_unref(bus);

    // Portal Response codes: 0 = success, 1 = user cancelled, 2+ = error/failure.
    if (!state.done || (state.code != 0 && state.code != 1)) {
        *failedOut = true;
        FreePortalResponseState(state);
        return {};
    }
    *failedOut = false;
    if (state.code == 1 || len(state.paths) == 0) {
        FreePortalResponseState(state);
        return {};
    }
    Str picked(state.paths.els, len(state.paths));
    if (filters.chosen) {
        *filters.chosen = MatchPortalChosenFilter(filters, state.chosenFilterName,
                                                  state.chosenFilterPats, picked);
    }
    TempStr result = StrDupTemp(picked);
    FreePortalResponseState(state);
    return result;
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
    if (!portalFailed) {
        if (len(portalPath) == 0) return {};
        return PathWithDefaultExtTemp(portalPath, opts.defaultExt);
    }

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
    TempStr path = RunPathDialogTemp(&zenity, &kdialog, kMaxPath - 1, &gLastPromptFailed);
    if (len(path) == 0) return {};
    return PathWithDefaultExtTemp(path, opts.defaultExt);
}

void PlatSetMouseCapture(Window* win, bool capture) {
    if (capture) {
        gMouseCaptureWin = win;
    } else if (gMouseCaptureWin == win) {
        gMouseCaptureWin = nullptr;
    }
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

static void OnActivationTokenDone(void* data, xdg_activation_token_v1* tok, const char* tokenStr) {
    auto* req = (WlActivationReq*)data;
    if (req) {
        VecRemove(gPendingActivations, req);
        Window* target = req->targetWin;
        bool alive = target && gWlApp && VecContains(gWlApp->windows, target) &&
                     target->plat && target->plat->surface;
        if (alive && gXdgActivation && tokenStr && tokenStr[0]) {
            xdg_activation_v1_activate(gXdgActivation, tokenStr, target->plat->surface);
            wl_display_flush(gWlDisplay);
        }
        delete req;
    }
    xdg_activation_token_v1_destroy(tok);
}

static const xdg_activation_token_v1_listener kActivationTokenListener = {
    .done = OnActivationTokenDone,
};

static void RequestActivation(Window* win) {
    if (!win || !win->plat || !win->plat->surface || !gXdgActivation || !gWlDisplay) return;
    xdg_activation_token_v1* tok = xdg_activation_v1_get_activation_token(gXdgActivation);
    if (!tok) return;
    auto* req = new WlActivationReq();
    req->token = tok;
    req->targetWin = win;
    VecAppend(gPendingActivations, req);
    xdg_activation_token_v1_add_listener(tok, &kActivationTokenListener, req);
    xdg_activation_token_v1_set_app_id(tok, "sumatrapdf");
    wl_surface* srcSurf = nullptr;
    if (gKeyboardWin && gKeyboardWin->plat) srcSurf = gKeyboardWin->plat->surface;
    else if (gPointerWin && gPointerWin->plat) srcSurf = gPointerWin->plat->surface;
    else if (win->opts.parent && win->opts.parent->plat) srcSurf = win->opts.parent->plat->surface;
    if (srcSurf) {
        xdg_activation_token_v1_set_surface(tok, srcSurf);
    }
    uint32_t serial = gLastInputSerial ? gLastInputSerial : gLastSerial;
    if (gWlSeat && serial) {
        xdg_activation_token_v1_set_serial(tok, serial, gWlSeat);
    }
    xdg_activation_token_v1_commit(tok);
    wl_display_flush(gWlDisplay);
}

void AppActivate(Window* win) {
    if (!win || !win->plat) return;
    RequestActivation(win);
}

void AppMinimize(Window* win) {
    if (win && win->plat && win->plat->xdgToplevel) {
        xdg_toplevel_set_minimized(win->plat->xdgToplevel);
        if (gWlDisplay) wl_display_flush(gWlDisplay);
    }
}

ScreenBounds WindowContentBounds(Window* win) {
    if (!win || !win->plat) return {};
    return {win->plat->posX, win->plat->posY, win->plat->dipW, win->plat->dipH};
}

ScreenBounds WindowFrameBounds(Window* win) {
    return WindowContentBounds(win);
}

ScreenBounds WindowDisplayBounds(Window* win);

void WindowSetFrameBounds(Window* win, ScreenBounds outer) {
    if (!win || !win->plat || outer.IsEmpty()) return;
    PlatWindow* pw = win->plat;
    pw->posX = outer.x;
    pw->posY = outer.y;

    if (pw->xdgToplevel) {
        ScreenBounds disp = WindowDisplayBounds(win);
        bool matchesDisplay = !disp.IsEmpty() && outer.w >= disp.w && outer.h >= disp.h;
        if (matchesDisplay && win->opts.maximizable) {
            if (!win->maximized) {
                xdg_toplevel_set_maximized(pw->xdgToplevel);
                wl_display_flush(gWlDisplay);
            }
            return;
        }
        if (win->maximized && !matchesDisplay) {
            xdg_toplevel_unset_maximized(pw->xdgToplevel);
        }
        pw->savedNormalW = outer.w;
        pw->savedNormalH = outer.h;
        pw->dipW = outer.w;
        pw->dipH = outer.h;
        pw->pxW = outer.w * pw->scale;
        pw->pxH = outer.h * pw->scale;
        if (!win->opts.resizable) {
            xdg_toplevel_set_min_size(pw->xdgToplevel, outer.w, outer.h);
            xdg_toplevel_set_max_size(pw->xdgToplevel, outer.w, outer.h);
        }
        if (pw->xdgSurface && pw->configured) {
            xdg_surface_set_window_geometry(pw->xdgSurface, 0, 0, pw->dipW, pw->dipH);
        }
        wl_display_flush(gWlDisplay);
        FrameConfigured(win);
        win->dirty = true;
        return;
    }

    if (pw->xdgPopup && pw->xdgPositioner) {
        pw->dipW = outer.w;
        pw->dipH = outer.h;
        pw->pxW = outer.w * pw->scale;
        pw->pxH = outer.h * pw->scale;
        ScreenBounds parentBounds = (win->opts.parent && win->opts.parent->plat)
                                        ? WindowContentBounds(win->opts.parent)
                                        : ScreenBounds{};
        xdg_positioner_set_size(pw->xdgPositioner, pw->dipW, pw->dipH);
        xdg_positioner_set_anchor_rect(pw->xdgPositioner, outer.x - parentBounds.x,
                                       outer.y - parentBounds.y, 1, 1);
        if (gXdgWmBaseVersion >= 3) {
            xdg_popup_reposition(pw->xdgPopup, pw->xdgPositioner, ++pw->repositionToken);
        }
        wl_display_flush(gWlDisplay);
        FrameConfigured(win);
        win->dirty = true;
        return;
    }

    pw->dipW = outer.w;
    pw->dipH = outer.h;
    pw->pxW = outer.w * pw->scale;
    pw->pxH = outer.h * pw->scale;
    FrameConfigured(win);
    win->dirty = true;
}

ScreenBounds WindowFrameForContent(Window* nearby, const WinOpts& opts, ScreenBounds content) {
    (void)nearby;
    (void)opts;
    return content;
}

ScreenBounds WindowDisplayBounds(Window* win) {
    if (WlOutputInfo* out = PrimaryOutputForWindow(win)) {
        int lw = 1920, lh = 1080;
        OutputLogicalSize(out, &lw, &lh);
        return {out->x, out->y, lw, lh};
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
    if (!win || !win->plat) return;
    win->plat->visible = visible;
    if (visible) {
        win->dirty = true;
        if (win->plat->surface && !win->plat->configured) {
            wl_surface_commit(win->plat->surface);
            wl_display_flush(gWlDisplay);
        }
        if (activate && win->opts.activatable) {
            RequestActivation(win);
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
    if (!win || !win->plat || !win->plat->visible) return;
    RequestActivation(win);
}

bool WindowIsActive(Window* win) {
    return win && win->active;
}

void PlatWindowSetParent(Window* win, Window* parent) {
    if (win && win->plat && win->plat->xdgToplevel) {
        xdg_toplevel* ptl = (parent && parent->plat) ? parent->plat->xdgToplevel : nullptr;
        xdg_toplevel_set_parent(win->plat->xdgToplevel, ptl);
        if (gWlDisplay) wl_display_flush(gWlDisplay);
    }
}

void PlatWindowSetModal(Window* dlg, Window* parent, bool on) {
    if (!dlg || !dlg->plat) return;
    PlatWindow* pw = dlg->plat;
    pw->isModal = on;
    if (on) {
        PlatWindowSetParent(dlg, parent);
        if (gXdgDialogWm && pw->xdgToplevel) {
            if (!pw->xdgDialog) {
                pw->xdgDialog = xdg_wm_dialog_v1_get_xdg_dialog(gXdgDialogWm, pw->xdgToplevel);
            }
            if (pw->xdgDialog) {
                xdg_dialog_v1_set_modal(pw->xdgDialog);
            }
        }
    } else {
        if (pw->xdgDialog) {
            xdg_dialog_v1_unset_modal(pw->xdgDialog);
            xdg_dialog_v1_destroy(pw->xdgDialog);
            pw->xdgDialog = nullptr;
        }
        PlatWindowSetParent(dlg, nullptr);
    }
    if (gWlDisplay) wl_display_flush(gWlDisplay);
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
    if (gWlDisplay) wl_display_flush(gWlDisplay);
}

void WindowSetFullScreen(Window* win, bool fullScreen) {
    if (!win || !win->plat || !win->plat->xdgToplevel) return;
    if (fullScreen) {
        xdg_toplevel_set_fullscreen(win->plat->xdgToplevel, nullptr);
    } else {
        xdg_toplevel_unset_fullscreen(win->plat->xdgToplevel);
    }
    if (gWlDisplay) wl_display_flush(gWlDisplay);
}

void AppWindowSetOpacity(Window* win, int percent) {
    if (!win || !win->plat) return;
    int clamped = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    PlatWindow* pw = win->plat;
    if (pw->opacityPercent == clamped && (!gAlphaModifierMgr || pw->alphaSurface || clamped >= 100)) {
        return;
    }
    pw->opacityPercent = clamped;
    if (gAlphaModifierMgr && pw->surface) {
        if (clamped >= 100) {
            if (pw->alphaSurface) {
                wp_alpha_modifier_surface_v1_destroy(pw->alphaSurface);
                pw->alphaSurface = nullptr;
            }
        } else {
            if (!pw->alphaSurface) {
                pw->alphaSurface =
                    wp_alpha_modifier_v1_get_surface(gAlphaModifierMgr, pw->surface);
            }
            if (pw->alphaSurface) {
                uint32_t mult = (uint32_t)((double)clamped / 100.0 * (double)UINT32_MAX + 0.5);
                wp_alpha_modifier_surface_v1_set_multiplier(pw->alphaSurface, mult);
            }
        }
        wl_surface_commit(pw->surface);
        if (gWlDisplay) wl_display_flush(gWlDisplay);
    }
    win->dirty = true;
}

bool PlatWindowCanBeTransparent() {
    return true;
}

void AppWindowSetClickThrough(Window* win, bool on) {
    if (!win || !win->plat || !win->plat->surface || !gWlCompositor) return;
    PlatWindow* pw = win->plat;
    if (pw->clickThrough == on) return;
    pw->clickThrough = on;
    if (on) {
        wl_region* empty = wl_compositor_create_region(gWlCompositor);
        if (empty) {
            wl_surface_set_input_region(pw->surface, empty);
            wl_region_destroy(empty);
        }
    } else {
        wl_surface_set_input_region(pw->surface, nullptr);
    }
    wl_surface_commit(pw->surface);
    if (gWlDisplay) wl_display_flush(gWlDisplay);
}

void AppDrag(Window* win) {
    if (win && win->plat && win->plat->xdgToplevel && gWlSeat && gLastPointerSerial) {
        gPointerButtons = 0;
        if (gMouseCaptureWin == win) gMouseCaptureWin = nullptr;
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
    CancelAsyncDnd();
    StrFree(gClipboard);
    StrFree(gClipboardPng);
    StrFree(gClipboardPaths);
    gClipboard = {};
    gClipboardPng = {};
    gClipboardPaths = {};
    DestroyAllOffers();
    for (int i = 0; i < len(gPendingActivations); i++) {
        WlActivationReq* req = gPendingActivations[i];
        if (req) {
            if (req->token) xdg_activation_token_v1_destroy(req->token);
            delete req;
        }
    }
    VecReset(gPendingActivations);
    gPointerWin = nullptr;
    gMouseCaptureWin = nullptr;
    gKeyboardWin = nullptr;
    gPointerButtons = 0;
    gSwallowedButtons = 0;
    if (gClipboardSource) {
        wl_data_source_destroy(gClipboardSource);
        gClipboardSource = nullptr;
    }
    if (gWlDataDevice) {
        wl_data_device_destroy(gWlDataDevice);
        gWlDataDevice = nullptr;
    }
    if (gWlDataMgr) {
        wl_data_device_manager_destroy(gWlDataMgr);
        gWlDataMgr = nullptr;
    }
    gWlDataMgrVersion = 0;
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
    gCursorThemeScale = 0;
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
        if (gOutputs[i]) {
            if (gOutputs[i]->output) wl_output_destroy(gOutputs[i]->output);
            delete gOutputs[i];
        }
    }
    VecReset(gOutputs);
    if (gAlphaModifierMgr) {
        wp_alpha_modifier_v1_destroy(gAlphaModifierMgr);
        gAlphaModifierMgr = nullptr;
    }
    if (gXdgDialogWm) {
        xdg_wm_dialog_v1_destroy(gXdgDialogWm);
        gXdgDialogWm = nullptr;
    }
    if (gXdgActivation) {
        xdg_activation_v1_destroy(gXdgActivation);
        gXdgActivation = nullptr;
    }
    if (gXdgDecoMgr) {
        zxdg_decoration_manager_v1_destroy(gXdgDecoMgr);
        gXdgDecoMgr = nullptr;
    }
    if (gXdgWmBase) {
        xdg_wm_base_destroy(gXdgWmBase);
        gXdgWmBase = nullptr;
    }
    gXdgWmBaseVersion = 0;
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
    WlOutputInfo* initialOut = PrimaryOutputForWindow(opts.parent);
    if (!opts.bounds.IsEmpty()) {
        pw->posX = opts.bounds.x;
        pw->posY = opts.bounds.y;
        if (opts.bounds.w > 0) dipW = opts.bounds.w;
        if (opts.bounds.h > 0) dipH = opts.bounds.h;
    } else if (initialOut) {
        pw->posX = initialOut->x;
        pw->posY = initialOut->y;
    }
    pw->dipW = dipW > 0 ? dipW : 800;
    pw->dipH = dipH > 0 ? dipH : 600;
    pw->savedNormalW = pw->dipW;
    pw->savedNormalH = pw->dipH;
    pw->scale = (initialOut && initialOut->scale > 0) ? initialOut->scale : 1;
    if (initialOut && initialOut->refreshMHz > 0) {
        pw->framePeriod = 1000.0 / (double)initialOut->refreshMHz;
    }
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
        ScreenBounds parentBounds = WindowContentBounds(opts.parent);
        bool hasBounds = !opts.bounds.IsEmpty() || opts.bounds.x != 0 || opts.bounds.y != 0;
        int ax = hasBounds ? (opts.bounds.x - parentBounds.x) : 0;
        int ay = hasBounds ? (opts.bounds.y - parentBounds.y) : 0;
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
        uint32_t grabSerial = gLastInputSerial ? gLastInputSerial : gLastSerial;
        if (gWlSeat && grabSerial) {
            xdg_popup_grab(pw->xdgPopup, gWlSeat, grabSerial);
        }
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
            bool wantClient = opts.clientTitleBar || opts.borderless || opts.frameless;
            uint32_t wantMode = wantClient
                                    ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                    : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
            zxdg_toplevel_decoration_v1_set_mode(pw->decoration, wantMode);
            pw->serverDecorated = !wantClient;
            pw->decoConfigured = false;
        }
        if (!opts.resizable) {
            xdg_toplevel_set_min_size(pw->xdgToplevel, pw->dipW, pw->dipH);
            xdg_toplevel_set_max_size(pw->xdgToplevel, pw->dipW, pw->dipH);
        } else {
            WindowSetMinSize(win, opts.minSize);
            WindowSetMaxSize(win, opts.maxSize);
        }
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
    if (gWakeFd[0] >= 0) {
        VecAppend(pfd, pollfd{gWakeFd[0], POLLIN, 0});
    }
    if (accessibilityFd >= 0) {
        VecAppend(pfd, pollfd{accessibilityFd, POLLIN, 0});
    }
    if (gAsyncDnd.fd >= 0) {
        VecAppend(pfd, pollfd{gAsyncDnd.fd, POLLIN, 0});
    }
    int own = len(pfd);
    for (int i = 0; i < nExtra; i++) {
        VecAppend(pfd, pollfd{extra[i].fd, (short)extra[i].events, 0});
    }
    if (poll(pfd.els, (nfds_t)len(pfd), timeoutMs) < 0) {
        int err = errno;
        VecClear(pfd);
        return err == EINTR ? 0 : POLLERR;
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
        if (wl_display_get_error(gWlDisplay) != 0) break;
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
        if (gAsyncDnd.fd >= 0) {
            double rem = gAsyncDnd.deadline - TimeNow();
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
                if (wlRevents & (POLLERR | POLLHUP | POLLNVAL)) {
                    wl_display_dispatch_pending(gWlDisplay);
                    break;
                }
            } else if (wlRevents & (POLLERR | POLLHUP | POLLNVAL)) {
                wl_display_cancel_read(gWlDisplay);
                break;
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

        if (gAsyncDnd.fd >= 0) {
            PumpAsyncDnd();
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
