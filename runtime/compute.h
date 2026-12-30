/* One pixel function shared verbatim by C and OpenCL C. Fixed point makes
 * the output deterministic. Coordinates and products fit signed 32 bits. */
#define REV_PIXEL \
inline unsigned rev_pixel(int x, int y, int w, int h, int a, int b, int tone) { \
    int u = (2*x-w)*5400/h, v = (2*y-h)*5400/h; \
    int i=0; \
    if (u < -8192 || u > 8192) return 0x100f1c; \
    while (i<256 && u*u+v*v < 67108864) { \
        int t = (u*u-v*v)/4096 + a; \
        v = (2*u*v)/4096 + b; \
        u=t; ++i; \
    } \
    if (i==256) return 0x0d1020; \
    int k = (i*8)%510; \
    if(k>255) k=510-k; \
    int r=12+k*243/255, g=14+k*k*219/65025, blue=32+k*171/255; \
    if (tone==1) return (g<<16)|(r<<8)|blue; \
    if (tone==2) return (blue<<16)|(g<<8)|r; \
    return (r<<16)|(g<<8)|blue; \
}
static REV_PIXEL
#define REV_QUOTE_IMPL(...) #__VA_ARGS__
#define REV_QUOTE(...) REV_QUOTE_IMPL(__VA_ARGS__)

#ifdef _WIN32
/* OpenCL 1.2 loader. No SDK or link dependency in compiled programs. */
typedef void *rev_cl;
typedef unsigned int rev_uint;
typedef unsigned long long rev_bits;
#define REV_CL_FUNCTIONS(F) \
 F(int,GetPlatformIDs,(rev_uint,rev_cl*,rev_uint*)) \
 F(int,GetDeviceIDs,(rev_cl,rev_bits,rev_uint,rev_cl*,rev_uint*)) \
 F(int,GetDeviceInfo,(rev_cl,rev_uint,size_t,void*,size_t*)) \
 F(rev_cl,CreateContext,(const intptr_t*,rev_uint,const rev_cl*,void*,void*,int*)) \
 F(rev_cl,CreateCommandQueue,(rev_cl,rev_cl,rev_bits,int*)) \
 F(rev_cl,CreateProgramWithSource,(rev_cl,rev_uint,const char**,const size_t*,int*)) \
 F(int,BuildProgram,(rev_cl,rev_uint,const rev_cl*,const char*,void*,void*)) \
 F(rev_cl,CreateKernel,(rev_cl,const char*,int*)) \
 F(rev_cl,CreateBuffer,(rev_cl,rev_bits,size_t,void*,int*)) \
 F(int,SetKernelArg,(rev_cl,rev_uint,size_t,const void*)) \
 F(int,EnqueueNDRangeKernel,(rev_cl,rev_cl,rev_uint,const size_t*,const size_t*,const size_t*,rev_uint,const rev_cl*,rev_cl*)) \
 F(int,EnqueueReadBuffer,(rev_cl,rev_cl,rev_uint,size_t,size_t,void*,rev_uint,const rev_cl*,rev_cl*)) \
 F(int,ReleaseMemObject,(rev_cl)) \
 F(int,ReleaseKernel,(rev_cl)) \
 F(int,ReleaseProgram,(rev_cl)) \
 F(int,ReleaseCommandQueue,(rev_cl)) \
 F(int,ReleaseContext,(rev_cl))

typedef struct {
#define REV_FIELD(ret,name,params) ret (WINAPI *name) params;
    REV_CL_FUNCTIONS(REV_FIELD)
    HMODULE dll;
    rev_cl device, context, queue, program, kernel;
    char name[256];
} rev_compute;
static rev_compute rev_cl_state;
static INIT_ONCE rev_cl_once = INIT_ONCE_STATIC_INIT;
static SRWLOCK rev_cl_lock = SRWLOCK_INIT;

static void rev_cl_cleanup(void) {
    rev_compute *c=&rev_cl_state;
    if (c->kernel) c->ReleaseKernel(c->kernel);
    if (c->program) c->ReleaseProgram(c->program);
    if (c->queue) c->ReleaseCommandQueue(c->queue);
    if (c->context) c->ReleaseContext(c->context);
    if (c->dll) FreeLibrary(c->dll);
    *c=(rev_compute){0};
}
static BOOL CALLBACK rev_cl_init(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    rev_compute *c=&rev_cl_state;
    c->dll=LoadLibraryExW(L"OpenCL.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!c->dll) return TRUE;
#define REV_LOAD(ret,name,params) \
    c->name=(ret (WINAPI *) params)GetProcAddress(c->dll,"cl" #name); if(!c->name) goto fail;
    REV_CL_FUNCTIONS(REV_LOAD)
    rev_cl platforms[16]={0};
    rev_uint count=0;
    if(c->GetPlatformIDs(16,platforms,&count)) goto fail;
    const char *src=REV_QUOTE(REV_PIXEL)
        " __kernel void draw(__global unsigned *dst,int w,int h,int a,int b,int tone){"
        " int x=get_global_id(0), y=get_global_id(1);"
        " dst[y*w+x]=rev_pixel(x,y,w,h,a,b,tone); }";
    for(rev_uint i=0;i<count && i<16;++i) {
        if(c->GetDeviceIDs(platforms[i],4,1,&c->device,NULL)) continue;
        c->context=c->CreateContext(NULL,1,&c->device,NULL,NULL,NULL);
        if(c->context) break;
    }
    if(!c->context) goto fail;
    c->queue=c->CreateCommandQueue(c->context,c->device,0,NULL);
    c->program=c->CreateProgramWithSource(c->context,1,&src,NULL,NULL);
    if(!c->queue || !c->program || c->BuildProgram(c->program,1,&c->device,NULL,NULL,NULL)) goto fail;
    c->kernel=c->CreateKernel(c->program,"draw",NULL);
    if(!c->kernel) goto fail;
    if(c->GetDeviceInfo(c->device,0x102B,sizeof c->name,c->name,NULL)) strcpy(c->name,"OpenCL GPU");
    c->name[255]=0;
    atexit(rev_cl_cleanup);
    return TRUE;
fail:
    rev_cl_cleanup();
    return TRUE;
}
static bool rev_cl_draw(int *args, char *pixels, size_t bytes) {
    rev_compute *c=&rev_cl_state;
    InitOnceExecuteOnce(&rev_cl_once,rev_cl_init,NULL,NULL);
    if(!c->kernel) return false;
    AcquireSRWLockExclusive(&rev_cl_lock);
    rev_cl buffer=c->CreateBuffer(c->context,2,bytes,NULL,NULL);
    int err=buffer ? c->SetKernelArg(c->kernel,0,sizeof buffer,&buffer) : -1;
    for(int i=0;i<5 && !err;i++) err=c->SetKernelArg(c->kernel,i+1,sizeof(int),args+i);
    size_t size[]={args[0],args[1]};
    if(!err) err=c->EnqueueNDRangeKernel(c->queue,c->kernel,2,NULL,size,NULL,0,NULL,NULL);
    if(!err) err=c->EnqueueReadBuffer(c->queue,buffer,1,0,bytes,pixels,0,NULL,NULL);
    if(buffer)c->ReleaseMemObject(buffer);
    ReleaseSRWLockExclusive(&rev_cl_lock);
    return !err;
}
#endif
REV_API rev_str rev_gpu_device(int line,int col) {
#ifdef _WIN32
    InitOnceExecuteOnce(&rev_cl_once,rev_cl_init,NULL,NULL);
    if(rev_cl_state.kernel) return rev_from_cstr(rev_cl_state.name);
#endif
    return (rev_str){0};
}
REV_API bool rev_render_julia(int64_t w,int64_t h,int64_t a,int64_t b,int64_t tone,bool gpu,
                             rev_str *out,int line,int col) {
    if(w<1 || w>4096 || h<1 || h>4096 || a < -8192 || a>8192 || b < -8192 || b>8192 || tone<0 || tone>2){
        *out=rev_from_cstr("invalid Julia dimensions, coordinates or palette");
        return false;
    }
    int64_t n=w*h*4;
    char *data=rev_alloc(n,1);
    if(gpu) {
        bool ok=false;
#ifdef _WIN32
        int args[]={(int)w,(int)h,(int)a,(int)b,(int)tone};
        ok=rev_cl_draw(args,data,(size_t)n);
#endif
        if(!ok){
            rev_free(data,n,1);
            *out=rev_from_cstr("OpenCL GPU unavailable or dispatch failed");
            return false;
        }
    } else {
        for(int y=0;y<h;y++) for(int x=0;x<w;x++){
            unsigned pixel=rev_pixel(x,y,(int)w,(int)h,(int)a,(int)b,(int)tone);
            memcpy(data+4*(y*w+x),&pixel,4);
        }
    }
    *out=(rev_str){.ptr=data,.len=n,.cap=n};
    return true;
}
