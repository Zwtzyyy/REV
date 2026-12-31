#ifdef REV_SURFACE
REV_API void rev_ui_surface(int64_t id,int64_t start,int64_t end,int64_t radius,int line,int col) {
    HWND ctrl=rev_ui_handle(id,line,col);
    rev_style *s=&rev_styles[id];
    if(!s->styled || s->bitmap || radius<0 || radius>4096)
        rev_panic("ui_surface requires a styled label or button and radius 0..4096",line,col);
    s->bg=rev_color(start);
    s->end=rev_color(end);
    s->radius=(int)radius;
    s->gradient=true;
    InvalidateRect(ctrl,NULL,FALSE);
}
static void rev_surface_fill(DRAWITEMSTRUCT *item,rev_style *s,COLORREF a) {
    HDC dc=item->hDC;
    RECT r=item->rcItem;
    if(r.right<=0 || r.bottom<=0) return;
    COLORREF b=s->gradient?s->end:a;
    if(s->gradient && (item->itemState & ODS_SELECTED))
        b=RGB(GetRValue(b)*4/5,GetGValue(b)*4/5,GetBValue(b)*4/5);
    int radius=s->gradient?s->radius:(s->button?8:0);
    if(radius>r.right/2) radius=r.right/2;
    if(radius>r.bottom/2) radius=r.bottom/2;
    int saved=SaveDC(dc);
    if(radius && saved) {
        HRGN clip=CreateRoundRectRgn(0,0,r.right+1,r.bottom+1,radius*2,radius*2);
        if(clip) { ExtSelectClipRgn(dc,clip,RGN_AND); DeleteObject(clip); }
    }
    if(a==b) {
        SetDCBrushColor(dc,a);
        FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
    } else {
        TRIVERTEX vertices[]={
            {0,0,GetRValue(a)*257,GetGValue(a)*257,GetBValue(a)*257,0},
            {r.right,r.bottom,GetRValue(b)*257,GetGValue(b)*257,GetBValue(b)*257,0}};
        GRADIENT_RECT rect={0,1};
        GradientFill(dc,vertices,2,&rect,1,GRADIENT_FILL_RECT_H);
    }
    if(saved) RestoreDC(dc,saved);
}
#endif
