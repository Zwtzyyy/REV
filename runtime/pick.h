/* The system's own window for choosing a folder. */
#ifdef _WIN32
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <initguid.h>
#include <shobjidl.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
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
#ifndef _WIN32
    /* Desktops come with one of these two. Neither is started through a shell. */
    extern char **environ;
    char *t = rev_path(title), *path = NULL;
    size_t len = 0;
    int code = 127;
    for (int turn = 0; turn < 2 && code == 127; turn++) {
        char *const gnome[] = {"zenity", "--file-selection", "--directory", "--title", t ? t : "", NULL};
        char *const kde[] = {"kdialog", "--title", t ? t : "", "--getexistingdirectory", NULL};
        const char *desktop = getenv("XDG_CURRENT_DESKTOP");
        char *const *how = (desktop && strstr(desktop, "KDE")) == !turn ? kde : gnome;
        int ends[2];
        pid_t pid;
        posix_spawn_file_actions_t to;
        if (pipe(ends)) break;
        fcntl(ends[0], F_SETFD, FD_CLOEXEC);
        fcntl(ends[1], F_SETFD, FD_CLOEXEC);
        posix_spawn_file_actions_init(&to);
        posix_spawn_file_actions_adddup2(&to, ends[1], 1);
        bool ran = !posix_spawnp(&pid, how[0], &to, NULL, how, environ);
        posix_spawn_file_actions_destroy(&to);
        close(ends[1]);
        len = 0;
        for (ssize_t n = 1; ran && n > 0;) {
            char *more = realloc(path, len + 4096);
            if (!more) rev_panic_memory();
            path = more;
            do n = read(ends[0], path + len, 4096); while (n < 0 && errno == EINTR);
            if (n > 0) len += (size_t)n;
        }
        close(ends[0]);
        int end = 0;
        while (ran && waitpid(pid, &end, 0) < 0 && errno == EINTR) {}
        code = ran && WIFEXITED(end) ? WEXITSTATUS(end) : 127;
    }
    free(t);
    if (code == 127) { free(path); rev_panic("choosing a folder needs `zenity` or `kdialog`, and neither is installed", line, col); }
    while (len && path[len - 1] == '\n') len--;
    bool ok = code == 0 && len && rev_is_utf8((unsigned char *)path, (int64_t)len);
    if (ok) { rev_drop_str(out); *out = rev_copy(path, (int64_t)len); }
    free(path);
#else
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
#endif
    return ok;
}
