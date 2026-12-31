/* The Windows window for choosing a folder. */
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <initguid.h>
#include <shobjidl.h>
REV_API bool rev_pick_folder(rev_str title, rev_str *out, int line, int col) {
    (void)line; (void)col;
    if (getenv("REV_INSPECT_STEPS")) {
        /* `rev inspect --pick` answers instead of a person. */
        char *s = rev_env_text("REV_INSPECT_PICK");
        bool answered = s && *s;
        if (answered) *out = rev_copy(s, (int64_t)strlen(s));
        free(s);
        return answered;
    }
    bool ok = false;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IFileOpenDialog *d = NULL;
    if (CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d) == S_OK) {
        wchar_t *t = rev_wide(title), *path = NULL;
        IShellItem *item = NULL;
        if (t) IFileOpenDialog_SetTitle(d, t);
        IFileOpenDialog_SetOptions(d, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        if (IFileOpenDialog_Show(d, GetActiveWindow()) == S_OK && IFileOpenDialog_GetResult(d, &item) == S_OK &&
            IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path) == S_OK) {
            rev_drop_str(out);
            *out = rev_narrow(path);
            ok = true;
        }
        CoTaskMemFree(path);
        if (item) IShellItem_Release(item);
        free(t);
        IFileOpenDialog_Release(d);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return ok;
}
