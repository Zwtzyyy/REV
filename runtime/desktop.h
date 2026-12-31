/* Per-control presentation state. Native controls retain input, focus and
 * accessible names. Only styled labels and buttons use custom drawing. */
typedef struct {
    COLORREF fg, bg;
    HFONT font;
    HBITMAP bitmap;
    void *pixels;
    int width, height, size, weight;
    bool button, styled;
#ifdef REV_SURFACE
    bool gradient;
    COLORREF end;
    int radius;
#endif
    RECT bounds;
} rev_style;
static rev_style rev_styles[256];
static HWND rev_ui_handle(int64_t id,int line,int col) {
    if(id<=0 || id>=rev_ui_count || !IsWindow(rev_ui_ctrls[id]) ||
       GetWindowThreadProcessId(rev_ui_ctrls[id],NULL)!=GetCurrentThreadId())
        rev_panic("invalid UI handle or thread",line,col);
    return rev_ui_ctrls[id];
}
static COLORREF rev_color(int64_t rgb) {
    return RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255);
}
/* Single top-level UI window. A one-shot timer absorbs missed frames
 * instead of queuing work and does not change the system timer resolution. */
static HANDLE rev_frame_timer;
static HWND rev_frame_window;
static int64_t rev_frame_period,rev_deadline;
static void rev_timer_stop(void) {
    if(rev_frame_timer) CloseHandle(rev_frame_timer);
    rev_frame_timer=NULL;
    rev_frame_window=NULL;
}
REV_API void rev_ui_fps(int64_t id,int64_t rate,int line,int col) {
    HWND win=rev_ui_handle(id,line,col);
    if(GetParent(win) || rate<0 || rate>100) rev_panic("expected a window and 0..100 fps",line,col);
    if(!rate) { rev_timer_stop(); return; }
    if(!rev_frame_timer) {
        rev_frame_timer=CreateWaitableTimerExW(NULL,NULL,2,TIMER_ALL_ACCESS);
        if(!rev_frame_timer) rev_frame_timer=CreateWaitableTimerW(NULL,FALSE,NULL);
        if(!rev_frame_timer) rev_panic("timer unavailable",line,col);
    }
    rev_frame_window=win;
    rev_frame_period=1000000000/rate;
    rev_deadline=rev_time_ns(line,col)+rev_frame_period;
}
static bool rev_wait_tick(int line,int col) {
    if(!rev_frame_timer || IsIconic(rev_frame_window)) return false;
    int64_t now=rev_time_ns(line,col);
    if(now<rev_deadline) {
        LARGE_INTEGER due;
        due.QuadPart=-((rev_deadline-now+99)/100);
        if(!SetWaitableTimer(rev_frame_timer,&due,0,NULL,NULL,FALSE)) rev_panic("frame timer failed",line,col);
        DWORD w=MsgWaitForMultipleObjectsEx(1,&rev_frame_timer,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(w==WAIT_FAILED) rev_panic("frame wait failed",line,col);
        if(w!=WAIT_OBJECT_0) return false;
        now=rev_time_ns(line,col);
    }
    rev_deadline+=rev_frame_period;
    if(rev_deadline<=now) rev_deadline=now+rev_frame_period;
    return true;
}
REV_API double rev_ui_ease(double t,int64_t mode,int line,int col) {
    if(mode<0 || mode>3 || !isfinite(t)) rev_panic("invalid easing input",line,col);
    if(t<=0) return 0;
    if(t>=1) return 1;
    double u=1-t;
    switch(mode) {
        case 0: return t;
        case 1: return t*t*(3-2*t);
        case 2: return 1-u*u*u;
        default: return 1-exp(-7*t)*(cos(11*t)+7.0/11*sin(11*t));
    }
}
/* REV_SURFACE_IMPL */
static void rev_ui_resize(HWND parent) {
    RECT rect;
    GetClientRect(parent,&rect);
    if(!rect.right || !rect.bottom) return;
    for(int i=1;i<rev_ui_count;i++){
        HWND ctrl=rev_ui_ctrls[i];
        if(!ctrl || GetParent(ctrl)!=parent) continue;
        rev_style *s=&rev_styles[i];
        if(!s->bounds.right || !s->bounds.bottom) continue;
        int w=(int)(intptr_t)GetPropW(parent,L"RevW");
        int h=(int)(intptr_t)GetPropW(parent,L"RevH");
        if(!w || !h) continue;
        MoveWindow(ctrl,MulDiv(s->bounds.left,rect.right,w),MulDiv(s->bounds.top,rect.bottom,h),
                   MulDiv(s->bounds.right,rect.right,w),MulDiv(s->bounds.bottom,rect.bottom,h),TRUE);
        if(s->styled){
            int px=MulDiv(s->size,rect.bottom,h);
            HFONT font=CreateFontW(-px,0,0,0,s->weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
            if(font){
                if(s->font) DeleteObject(s->font);
                s->font=font;
            }
        }
        InvalidateRect(ctrl,NULL,FALSE);
    }
}
static void rev_draw_item(DRAWITEMSTRUCT *d) {
    if(!d || d->CtlID==0 || d->CtlID>=(unsigned)rev_ui_count) return;
    rev_style *s=&rev_styles[d->CtlID];
    RECT r=d->rcItem;
    HDC dc=d->hDC;
    int saved=SaveDC(dc);
    if(s->bitmap){
        HDC src=CreateCompatibleDC(dc);
        HGDIOBJ prev=SelectObject(src,s->bitmap);
        SetStretchBltMode(dc,HALFTONE);
        SetBrushOrgEx(dc,0,0,NULL);
        int width=r.right,height=r.bottom;
        if((int64_t)width*s->height > (int64_t)height*s->width)
            width=MulDiv(height,s->width,s->height);
        else height=MulDiv(width,s->height,s->width);
        FillRect(dc,&r,rev_ui_bg_brush);
        StretchBlt(dc,(r.right-width)/2,(r.bottom-height)/2,width,height,src,0,0,s->width,s->height,SRCCOPY);
        SelectObject(src,prev);
        DeleteDC(src);
    }else{
        FillRect(dc,&r,rev_ui_bg_brush);
        COLORREF bg=s->bg;
        if(d->itemState & ODS_SELECTED) bg=RGB(GetRValue(bg)*4/5,GetGValue(bg)*4/5,GetBValue(bg)*4/5);
#ifdef REV_SURFACE
        rev_surface_fill(d,s,bg);
#else
        SelectObject(dc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc,bg);
        SelectObject(dc,GetStockObject(NULL_PEN));
        if(s->button) RoundRect(dc,0,0,r.right,r.bottom,16,16);
        else Rectangle(dc,0,0,r.right,r.bottom);
#endif
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,s->fg);
        SelectObject(dc,s->font ? s->font : rev_ui_font);
        wchar_t text[1024];
        GetWindowTextW(d->hwndItem,text,1024);
        DrawTextW(dc,text,-1,&r,DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|(s->button?DT_CENTER:DT_LEFT));
        if(d->itemState & ODS_FOCUS){InflateRect(&r,-5,-5);DrawFocusRect(dc,&r);}
    }
    RestoreDC(dc,saved);
    GdiFlush();
}
REV_API void rev_ui_layout(int64_t id,int64_t w,int64_t h,int line,int col) {
    HWND parent=rev_ui_handle(id,line,col);
    if(GetParent(parent) || w<1 || w>16384 || h<1 || h>16384)
        rev_panic("invalid design size",line,col);
    SetPropW(parent,L"RevW",(HANDLE)(intptr_t)w);
    SetPropW(parent,L"RevH",(HANDLE)(intptr_t)h);
    rev_ui_resize(parent);
}
REV_API void rev_ui_style(int64_t id,int64_t fg,int64_t bg,int64_t size,int64_t weight,int line,int col) {
    HWND ctrl=rev_ui_handle(id,line,col);
    wchar_t kind[32]={0};
    GetClassNameW(ctrl,kind,32);
    bool button=!lstrcmpiW(kind,L"Button");
    if((!button && lstrcmpiW(kind,L"Static")) || size<6 || size>256 || weight<1 || weight>1000)
        rev_panic("style needs a button or label and valid font",line,col);
    rev_style *s=&rev_styles[id];
#ifdef REV_SURFACE
    s->gradient=false;
#endif
    s->styled=true; s->button=button; s->fg=rev_color(fg); s->bg=rev_color(bg);
    s->size=(int)size; s->weight=(int)weight;
    if(s->font) DeleteObject(s->font);
    HWND parent=GetParent(ctrl);
    int h=(int)(intptr_t)GetPropW(parent,L"RevH");
    RECT rect;
    GetClientRect(parent,&rect);
    int px=h && rect.bottom ? MulDiv(s->size,rect.bottom,h) : s->size;
    s->font=CreateFontW(-px,0,0,0,s->weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    LONG_PTR style=GetWindowLongPtrW(ctrl,GWL_STYLE);
    if(button) SetWindowLongPtrW(ctrl,GWL_STYLE,(style & ~BS_TYPEMASK)|BS_OWNERDRAW|WS_TABSTOP);
    else SetWindowLongPtrW(ctrl,GWL_STYLE,(style & ~SS_TYPEMASK)|SS_OWNERDRAW);
    InvalidateRect(ctrl,NULL,TRUE);
}
static int64_t rev_frame_id;
static void rev_ui_prepare_pixels(int64_t id,int64_t w,int64_t h,int line,int col) {
    rev_ui_handle(id,line,col);
    if(id==rev_frame_id) rev_panic("cannot replace an active frame",line,col);
    rev_style *s=&rev_styles[id];
    if(!s->styled) rev_ui_style(id,0,0,14,400,line,col);
    if(s->button) rev_panic("pixels need a label",line,col);
    /* Paint and update on the same thread. Flush pending GDI reads before
       overwriting a DIB. Reuse its capacity across same-size edits. */
    if(s->bitmap && s->width==w && s->height==h) {
        GdiFlush();
        return;
    }
    BITMAPINFO info={0};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=(LONG)w;
    info.bmiHeader.biHeight=-(LONG)h;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    void *bits=NULL;
    HBITMAP bitmap=CreateDIBSection(NULL,&info,DIB_RGB_COLORS,&bits,NULL,0);
    if(!bitmap) rev_panic_memory();
    if(s->bitmap) DeleteObject(s->bitmap);
    s->pixels=bits; s->bitmap=bitmap; s->width=(int)w; s->height=(int)h;
}

REV_API void rev_ui_pixels(int64_t id,rev_str pixels,int64_t w,int64_t h,int line,int col) {
    if(w<1 || h<1 || w>4096 || h>4096 || rev_str_len(pixels)!=w*h*4)
        rev_panic("expected four bytes per pixel",line,col);
    rev_ui_prepare_pixels(id,w,h,line,col);
    memcpy(rev_styles[id].pixels,rev_str_ptr(&pixels),(size_t)(w*h*4));
    InvalidateRect(rev_ui_ctrls[id],NULL,FALSE);
}
