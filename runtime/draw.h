/* One active frame per UI thread. GDI+ writes into the existing DIB. */
#include <gdiplus/gdiplus.h>
static ULONG_PTR rev_gdip_token;
static GpBitmap *rev_frame_bitmap;
static GpGraphics *rev_graphics;
static GpSolidFill *rev_fill;
static GpPen *rev_stroke;

static void rev_release_frame(void) {
    if(rev_graphics) GdipDeleteGraphics(rev_graphics);
    if(rev_frame_bitmap) GdipDisposeImage((GpImage *)rev_frame_bitmap);
    rev_graphics=NULL;
    rev_frame_bitmap=NULL;
    rev_frame_id=0;
}
static void rev_draw_cleanup(HWND parent) {
    if(rev_frame_id) rev_release_frame();
    if(rev_fill) GdipDeleteBrush((GpBrush *)rev_fill);
    if(rev_stroke) GdipDeletePen(rev_stroke);
    if(rev_gdip_token) GdiplusShutdown(rev_gdip_token);
    rev_fill=NULL; rev_stroke=NULL; rev_gdip_token=0;
}
#define REV_GDIP(expr) do { if((expr)!=Ok) rev_panic("graphics operation failed",line,col); } while(0)
REV_API void rev_ui_draw_begin(int64_t id,int64_t width,int64_t height,int64_t rgb,int line,int col) {
    rev_ui_handle(id,line,col);
    if(rev_frame_id || width<1 || height<1 || width>4096 || height>4096)
        rev_panic("invalid or nested drawing frame",line,col);
    if(!rev_gdip_token) {
        GdiplusStartupInput config={1};
        REV_GDIP(GdiplusStartup(&rev_gdip_token,&config,NULL));
        REV_GDIP(GdipCreateSolidFill(0xffffffff,&rev_fill));
        REV_GDIP(GdipCreatePen1(0xffffffff,1,UnitPixel,&rev_stroke));
        REV_GDIP(GdipSetPenLineCap197819(rev_stroke,LineCapRound,LineCapRound,DashCapRound));
    }
    rev_ui_prepare_pixels(id,width,height,line,col);
    rev_style *s=&rev_styles[id];
    rev_frame_id=id;
    REV_GDIP(GdipCreateBitmapFromScan0((int)width,(int)height,(int)width*4,PixelFormat32bppPARGB,
        (BYTE *)s->pixels,&rev_frame_bitmap));
    REV_GDIP(GdipGetImageGraphicsContext((GpImage *)rev_frame_bitmap,&rev_graphics));
    REV_GDIP(GdipSetSmoothingMode(rev_graphics,SmoothingModeAntiAlias));
    REV_GDIP(GdipGraphicsClear(rev_graphics,0xff000000u|(uint32_t)rgb));
}
static void rev_frame_check(int64_t id,int line,int col) {
    if(!rev_graphics || id!=rev_frame_id) rev_panic("draw outside active frame",line,col);
    rev_ui_handle(id,line,col);
}
static float rev_coord(double x,int line,int col) {
    if(!isfinite(x) || fabs(x)>1000000) rev_panic("invalid drawing coordinate",line,col);
    return (float)x;
}
#define REV_X(v) rev_coord(v,line,col)
REV_API void rev_ui_draw_line(int64_t id,double x,double y,double u,double v,double width,int64_t argb,int line,int col) {
    rev_frame_check(id,line,col);
    if(!(width>0 && width<=4096)) rev_panic("invalid stroke width",line,col);
    REV_GDIP(GdipSetPenColor(rev_stroke,(ARGB)argb));
    REV_GDIP(GdipSetPenWidth(rev_stroke,(float)width));
    REV_GDIP(GdipDrawLine(rev_graphics,rev_stroke,REV_X(x),REV_X(y),REV_X(u),REV_X(v)));
}
REV_API void rev_ui_draw_disc(int64_t id,double x,double y,double r,int64_t argb,int line,int col) {
    rev_frame_check(id,line,col);
    if(!(r>=0 && r<=16384)) rev_panic("invalid radius",line,col);
    REV_GDIP(GdipSetSolidFillColor(rev_fill,(ARGB)argb));
    REV_GDIP(GdipFillEllipse(rev_graphics,(GpBrush *)rev_fill,REV_X(x-r),REV_X(y-r),(float)(2*r),(float)(2*r)));
}
REV_API void rev_ui_draw_triangle(int64_t id,double x,double y,double u,double v,double a,double b,int64_t argb,int line,int col) {
    rev_frame_check(id,line,col);
    GpPointF points[]={{REV_X(x),REV_X(y)},{REV_X(u),REV_X(v)},{REV_X(a),REV_X(b)}};
    REV_GDIP(GdipSetSolidFillColor(rev_fill,(ARGB)argb));
    REV_GDIP(GdipFillPolygon(rev_graphics,(GpBrush *)rev_fill,points,3,FillModeWinding));
}
REV_API void rev_ui_draw_end(int64_t id,int line,int col) {
    rev_frame_check(id,line,col);
    REV_GDIP(GdipFlush(rev_graphics,FlushIntentionSync));
    rev_release_frame();
    InvalidateRect(rev_ui_ctrls[id],NULL,FALSE);
}
