/* Single-window WebView2 host. The owning UI thread pumps the STA. */
#include <WebView2.h>
#include <shlobj.h>
static HWND rev_web_window;
static ICoreWebView2Controller *rev_controller;
static ICoreWebView2 *rev_web;
static wchar_t *rev_web_html;
static rev_str rev_messages[64];
static int rev_head,rev_count;
static bool rev_web_failed,rev_web_used;

static void rev_web_resize(HWND hwnd) {
    if(hwnd==rev_web_window && rev_controller) {
        RECT rect;
        GetClientRect(hwnd,&rect);
        ICoreWebView2Controller_put_Bounds(rev_controller,rect);
    }
}
static void rev_web_close(HWND hwnd) {
    if(hwnd!=rev_web_window) return;
    rev_web_window=NULL;
    if(rev_controller) ICoreWebView2Controller_Close(rev_controller);
    if(rev_web) ICoreWebView2_Release(rev_web);
    if(rev_controller) ICoreWebView2Controller_Release(rev_controller);
    rev_controller=NULL; rev_web=NULL;
    free(rev_web_html); rev_web_html=NULL;
    while(rev_count) {
        rev_drop_str(&rev_messages[rev_head]);
        rev_head=(rev_head+1)%64;
        --rev_count;
    }
}
static wchar_t *rev_web_text(rev_str text) {
    int64_t n=rev_str_len(text);
    if(n<0 || n>2097152 || (n && memchr(rev_str_ptr(&text),0,(size_t)n))) return NULL;
    int len=n ? MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,rev_str_ptr(&text),(int)n,NULL,0) : 0;
    if(n && !len) return NULL;
    wchar_t *wide=calloc((size_t)len+1,sizeof(wchar_t));
    if(!wide) rev_panic_memory();
    if(len) MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,rev_str_ptr(&text),(int)n,wide,len);
    return wide;
}
/* Static COM handlers live for the process. */
#define REV_HANDLER(name,T,A,B) \
static HRESULT STDMETHODCALLTYPE name##_invoke(T *, A, B); \
static HRESULT STDMETHODCALLTYPE name##_query(T *self,REFIID iid,void **obj) { \
    if(!obj) return E_POINTER; \
    *obj=NULL; \
    if(!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_##T)) return E_NOINTERFACE; \
    *obj=self; return S_OK; \
} \
static ULONG STDMETHODCALLTYPE name##_ref(T *self) { return 1; } \
static T##Vtbl name##_table={name##_query,name##_ref,name##_ref,name##_invoke}; \
static T name={&name##_table}; \
static HRESULT STDMETHODCALLTYPE name##_invoke(T *self,A first,B second)

REV_HANDLER(rev_received,ICoreWebView2WebMessageReceivedEventHandler,ICoreWebView2 *,ICoreWebView2WebMessageReceivedEventArgs *) {
    LPWSTR source=NULL,value=NULL;
    if(!rev_web_window || !second || rev_count==64) return S_OK;
    if(SUCCEEDED(ICoreWebView2WebMessageReceivedEventArgs_get_Source(second,&source)) &&
       source && !wcscmp(source,L"about:blank") &&
       SUCCEEDED(ICoreWebView2WebMessageReceivedEventArgs_TryGetWebMessageAsString(second,&value)) && value) {
        int n=WideCharToMultiByte(CP_UTF8,0,value,-1,NULL,0,NULL,NULL);
        if(n>0 && n<=65537) {
            char *bytes=rev_alloc(n,1);
            WideCharToMultiByte(CP_UTF8,0,value,-1,bytes,n,NULL,NULL);
            rev_messages[(rev_head+rev_count)%64]=(rev_str){.ptr=bytes,.len=n-1,.cap=n};
            ++rev_count;
        }
    }
    CoTaskMemFree(value); CoTaskMemFree(source);
    return S_OK;
}
REV_HANDLER(rev_navigation,ICoreWebView2NavigationStartingEventHandler,ICoreWebView2 *,ICoreWebView2NavigationStartingEventArgs *) {
    static bool initial=true;
    LPWSTR uri=NULL;
    if(FAILED(ICoreWebView2NavigationStartingEventArgs_get_Uri(second,&uri)) ||
       !initial || !uri || (wcscmp(uri,L"about:blank") && wcsncmp(uri,L"data:text/html",14)))
        ICoreWebView2NavigationStartingEventArgs_put_Cancel(second,TRUE);
    initial=false;
    CoTaskMemFree(uri);
    return S_OK;
}
REV_HANDLER(rev_popup,ICoreWebView2NewWindowRequestedEventHandler,ICoreWebView2 *,ICoreWebView2NewWindowRequestedEventArgs *) {
    return ICoreWebView2NewWindowRequestedEventArgs_put_Handled(second,TRUE);
}
REV_HANDLER(rev_control_ready,ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,HRESULT,ICoreWebView2Controller *) {
    if(!rev_web_window) return S_OK;
    if(FAILED(first) || !second) { rev_web_failed=true; return S_OK; }
    rev_controller=second;
    ICoreWebView2Controller_AddRef(second);
    rev_web_resize(rev_web_window);
    EventRegistrationToken token;
    rev_web_failed=FAILED(ICoreWebView2Controller_get_CoreWebView2(second,&rev_web)) ||
        FAILED(ICoreWebView2_add_NavigationStarting(rev_web,&rev_navigation,&token)) ||
        FAILED(ICoreWebView2_add_NewWindowRequested(rev_web,&rev_popup,&token)) ||
        FAILED(ICoreWebView2_add_WebMessageReceived(rev_web,&rev_received,&token)) ||
        FAILED(ICoreWebView2_NavigateToString(rev_web,rev_web_html));
    free(rev_web_html); rev_web_html=NULL;
    return S_OK;
}
REV_HANDLER(rev_env_ready,ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,HRESULT,ICoreWebView2Environment *) {
    if(rev_web_window) rev_web_failed=FAILED(first) || !second ||
        FAILED(ICoreWebView2Environment_CreateCoreWebView2Controller(second,rev_web_window,&rev_control_ready));
    return S_OK;
}
static bool rev_web_pump(void) {
    MSG msg;
    if(GetMessageW(&msg,NULL,0,0)<=0) return false;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
    return rev_web_window!=NULL && !rev_web_failed;
}
REV_API bool rev_ui_web_open(int64_t id,rev_str html,int line,int col) {
    HWND win=rev_ui_handle(id,line,col);
    if(rev_web_used || GetParent(win) || !rev_str_len(html)) return false;
    wchar_t profile[MAX_PATH],exe[MAX_PATH];
    DWORD length=GetModuleFileNameW(NULL,exe,MAX_PATH);
    if(!length || length>=MAX_PATH ||
       FAILED(SHGetFolderPathW(NULL,CSIDL_LOCAL_APPDATA,NULL,0,profile))) return false;
    uint32_t hash=0;
    for(DWORD i=0;i<length;i++) hash=hash*31u+exe[i];
    size_t off=wcslen(profile);
    if(off+24>=MAX_PATH) return false;
    swprintf(profile+off,MAX_PATH-off,L"\\REV-Web-%08x",(unsigned)hash);
    rev_web_html=rev_web_text(html);
    if(!rev_web_html) return false;
    rev_web_used=true;
    rev_web_window=win;
    if(FAILED(CoInitializeEx(NULL,COINIT_APARTMENTTHREADED)) ||
       FAILED(CreateCoreWebView2EnvironmentWithOptions(NULL,profile,NULL,&rev_env_ready))) rev_web_failed=true;
    while(!rev_web && !rev_web_failed && rev_web_window) if(!rev_web_pump()) break;
    if(rev_web_failed || !rev_web) { rev_web_close(win); return false; }
    return true;
}
REV_API bool rev_ui_web_next(rev_str *out,int line,int col) {
    if(!rev_web_window || GetWindowThreadProcessId(rev_web_window,NULL)!=GetCurrentThreadId()) return false;
    while(!rev_count) if(!rev_web_pump()) return false;
    *out=rev_messages[rev_head];
    rev_head=(rev_head+1)%64; --rev_count;
    return true;
}
REV_API bool rev_ui_web_send(rev_str text,int line,int col) {
    if(!rev_web || GetWindowThreadProcessId(rev_web_window,NULL)!=GetCurrentThreadId()) return false;
    wchar_t *wide=rev_web_text(text);
    if(!wide) return false;
    HRESULT hr=ICoreWebView2_PostWebMessageAsString(rev_web,wide);
    free(wide);
    return SUCCEEDED(hr);
}
