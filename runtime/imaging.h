/* Image values are eight little-endian dimension bytes followed by straight
 * BGRA8 pixels. Validate the packet on every public boundary. */
#ifdef _WIN32
#include <wincodec.h>
#include <commdlg.h>

static bool rev_dimensions(UINT w, UINT h) {
    return w && h && w<=16384 && h<=16384 && (uint64_t)w*h<=33554432;
}
static const unsigned char *rev_frame(rev_str data, UINT *w, UINT *h, int line, int col) {
    const char *p=rev_str_ptr(&data);
    if(rev_str_len(data)<8) rev_panic("short image header",line,col);
    memcpy(w,p,4);
    memcpy(h,p+4,4);
    if(!rev_dimensions(*w,*h) || rev_str_len(data)!=8+4*(int64_t)(*w)*(*h))
        rev_panic("invalid BGRA image",line,col);
    return (const unsigned char *)p+8;
}
static rev_str rev_frame_alloc(UINT w, UINT h) {
    int64_t n=8+4*(int64_t)w*h;
    rev_str image={.ptr=rev_alloc(n,1),.len=n,.cap=n};
    memcpy(image.ptr,&w,4);
    memcpy(image.ptr+4,&h,4);
    return image;
}
static bool rev_image_path(rev_str path,wchar_t *wide) {
    int64_t n=rev_str_len(path);
    if(n<=0 || n>=MAX_PATH*4 || memchr(rev_str_ptr(&path),0,(size_t)n)) return false;
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,rev_str_ptr(&path),(int)n,wide,MAX_PATH-1);
    wide[count]=0;
    return count>0;
}
static bool rev_factory(IWICImagingFactory **factory) {
    return SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,
        &IID_IWICImagingFactory,(void **)factory));
}
#define REV_WIC(call) do { if(FAILED(call)) goto done; } while(0)
REV_API bool rev_image_open(rev_str path,rev_str *out,int line,int col) {
    wchar_t file[MAX_PATH];
    IWICImagingFactory *factory=NULL;
    IWICBitmapDecoder *decoder=NULL;
    IWICBitmapFrameDecode *frame=NULL;
    IWICFormatConverter *convert=NULL;
    UINT w=0,h=0;
    bool ok=false;
    rev_str image={0};
    HRESULT init=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if((FAILED(init) && init!=RPC_E_CHANGED_MODE) || !rev_image_path(path,file) || !rev_factory(&factory)) goto done;
    REV_WIC(IWICImagingFactory_CreateDecoderFromFilename(factory,file,NULL,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder));
    REV_WIC(IWICBitmapDecoder_GetFrame(decoder,0,&frame));
    REV_WIC(IWICBitmapFrameDecode_GetSize(frame,&w,&h));
    if(!rev_dimensions(w,h)) goto done;
    REV_WIC(IWICImagingFactory_CreateFormatConverter(factory,&convert));
    REV_WIC(IWICFormatConverter_Initialize(convert,(IWICBitmapSource *)frame,&GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone,NULL,0.0,WICBitmapPaletteTypeCustom));
    image=rev_frame_alloc(w,h);
    REV_WIC(IWICFormatConverter_CopyPixels(convert,NULL,4*w,4*w*h,(BYTE *)image.ptr+8));
    ok=true;
done:
    if(convert) IWICFormatConverter_Release(convert);
    if(frame) IWICBitmapFrameDecode_Release(frame);
    if(decoder) IWICBitmapDecoder_Release(decoder);
    if(factory) IWICImagingFactory_Release(factory);
    if(SUCCEEDED(init)) CoUninitialize();
    if(!ok) rev_drop_str(&image);
    *out=ok ? image : rev_from_cstr("Cannot open image. Check format and size.");
    return ok;
}
REV_API bool rev_image_save_png(rev_str path,rev_str data,rev_str *err,int line,int col) {
    UINT w,h;
    const unsigned char *src=rev_frame(data,&w,&h,line,col);
    wchar_t file[MAX_PATH],full[MAX_PATH],tmp[MAX_PATH]={0},*name=NULL;
    IWICImagingFactory *factory=NULL;
    IWICStream *stream=NULL;
    IWICBitmapEncoder *encoder=NULL;
    IWICBitmapFrameEncode *frame=NULL;
    WICPixelFormatGUID fmt=GUID_WICPixelFormat32bppBGRA;
    bool ok=false,created=false;
    HRESULT init=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if((FAILED(init) && init!=RPC_E_CHANGED_MODE) || !rev_image_path(path,file) || !rev_factory(&factory)) goto done;
    DWORD length=GetFullPathNameW(file,MAX_PATH,full,&name);
    if(!length || length>=MAX_PATH || !name || length<5 || lstrcmpiW(full+length-4,L".png")) goto done;
    wcscpy(file,full);
    *name=0;
    if(!GetTempFileNameW(full,L"REV",0,tmp)) goto done;
    created=true;
    REV_WIC(IWICImagingFactory_CreateStream(factory,&stream));
    REV_WIC(IWICStream_InitializeFromFilename(stream,tmp,GENERIC_WRITE));
    REV_WIC(IWICImagingFactory_CreateEncoder(factory,&GUID_ContainerFormatPng,NULL,&encoder));
    REV_WIC(IWICBitmapEncoder_Initialize(encoder,(IStream *)stream,WICBitmapEncoderNoCache));
    REV_WIC(IWICBitmapEncoder_CreateNewFrame(encoder,&frame,NULL));
    REV_WIC(IWICBitmapFrameEncode_Initialize(frame,NULL));
    REV_WIC(IWICBitmapFrameEncode_SetSize(frame,w,h));
    REV_WIC(IWICBitmapFrameEncode_SetPixelFormat(frame,&fmt));
    if(!IsEqualGUID(&fmt,&GUID_WICPixelFormat32bppBGRA)) goto done;
    REV_WIC(IWICBitmapFrameEncode_WritePixels(frame,h,4*w,4*w*h,(BYTE *)src));
    REV_WIC(IWICBitmapFrameEncode_Commit(frame));
    REV_WIC(IWICBitmapEncoder_Commit(encoder));
    ok=true;
done:
    if(frame) IWICBitmapFrameEncode_Release(frame);
    if(encoder) IWICBitmapEncoder_Release(encoder);
    if(stream) IWICStream_Release(stream);
    if(factory) IWICImagingFactory_Release(factory);
    if(SUCCEEDED(init)) CoUninitialize();
    if(ok) ok=MoveFileExW(tmp,file,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
    if(!ok && created) DeleteFileW(tmp);
    if(!ok) *err=rev_from_cstr("Cannot save. Choose a writable .png file.");
    return ok;
}
REV_API rev_str rev_ui_image_path(int64_t id,bool save,int line,int col) {
    wchar_t path[MAX_PATH]={0};
    OPENFILENAMEW dialog={0};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=rev_ui_handle(id,line,col);
    dialog.lpstrFilter=save ? L"PNG image\0*.png\0" : L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff\0All files\0*.*\0";
    dialog.lpstrFile=path;
    dialog.nMaxFile=MAX_PATH;
    dialog.lpstrDefExt=save ? L"png" : NULL;
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(!(save?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog))) return (rev_str){0};
    char utf8[MAX_PATH*4];
    int n=WideCharToMultiByte(CP_UTF8,0,path,-1,utf8,sizeof utf8,NULL,NULL);
    return n>1 ? rev_copy(utf8,n-1) : (rev_str){0};
}
static int rev_adjust(int64_t x) { return x<-100 ? -100 : x>100 ? 100 : (int)x; }
static unsigned char rev_clip(int x) { return (unsigned char)(x<0?0:x>255?255:x); }
REV_API rev_str rev_image_grade(rev_str data,int64_t light,int64_t contrast,int64_t saturation,
                               int64_t warmth,int line,int col) {
    UINT w,h;
    const unsigned char *src=rev_frame(data,&w,&h,line,col);
    rev_str result=rev_frame_alloc(w,h);
    unsigned char *dst=(unsigned char *)result.ptr+8;
    int c=100+rev_adjust(contrast), s=100+rev_adjust(saturation);
    int bias=128+rev_adjust(light), t=rev_adjust(warmth)/2;
    for(UINT i=0;i<4*w*h;i+=4) {
        int y=(19*src[i]+183*src[i+1]+54*src[i+2]+128)>>8;
        for(int k=0;k<3;k++) {
            int value=(src[i+k]-y)*s+(y-128)*100;
            dst[i+k]=rev_clip(value*c/10000+bias+(k-1)*t);
        }
        dst[i+3]=src[i+3];
    }
    return result;
}
/* Rotate clockwise, then optionally reflect the displayed horizontal axis. */
REV_API rev_str rev_image_transform(rev_str data,int64_t turns,bool mirror,int line,int col) {
    UINT w,h;
    const unsigned char *src=rev_frame(data,&w,&h,line,col);
    UINT q=(UINT)((uint64_t)turns & 3);
    UINT dw=(q&1)?h:w, dh=(q&1)?w:h;
    rev_str out=rev_frame_alloc(dw,dh);
    for(UINT y=0;y<dh;++y) for(UINT x=0;x<dw;++x) {
        UINT u=mirror?dw-1-x:x;
        UINT sx=q==0?u:q==1?y:q==2?w-1-u:w-1-y;
        UINT sy=q==0?y:q==1?h-1-u:q==2?h-1-y:u;
        memcpy(out.ptr+8+4*(y*dw+x),src+4*(sy*w+sx),4);
    }
    return out;
}
REV_API rev_str rev_image_thumbnail(rev_str data,int64_t edge,int line,int col) {
    UINT w,h;
    const unsigned char *src=rev_frame(data,&w,&h,line,col);
    if(edge<1 || edge>4096) rev_panic("invalid thumbnail size",line,col);
    UINT longest=w>h?w:h;
    if(longest<=edge) return rev_copy((const char *)src-8,8+4*w*h);
    UINT dw=(UINT)((w*edge+longest-1)/longest), dh=(UINT)((h*edge+longest-1)/longest);
    rev_str out=rev_frame_alloc(dw,dh);
    for(UINT y=0;y<dh;y++) for(UINT x=0;x<dw;x++) {
        UINT sx=x*w/dw, sy=y*h/dh;
        memcpy(out.ptr+8+4*(y*dw+x),src+4*(sy*w+sx),4);
    }
    return out;
}
REV_API void rev_ui_photo(int64_t id,rev_str data,int line,int col) {
    UINT w,h;
    const unsigned char *src=rev_frame(data,&w,&h,line,col);
    if(w>4096 || h>4096) rev_panic("use image_thumbnail before preview",line,col);
    rev_str view={.ptr=(char *)src,.len=4*w*h,.cap=0};
    rev_ui_pixels(id,view,w,h,line,col);
    DIBSECTION dib;
    if(!GetObjectW(rev_styles[id].bitmap,sizeof dib,&dib)) return;
    unsigned char *p=(unsigned char *)dib.dsBm.bmBits;
    if(!p) return;
    for(UINT i=0;i<w*h;i++,p+=4) if(p[3]!=255) {
        int base=(((i%w)/12+(i/w)/12)%2) ? 58 : 40;
        for(int j=0;j<3;j++) p[j]=(p[j]*p[3]+base*(255-p[3])+127)/255;
    }
}
#endif
