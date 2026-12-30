/* UEFI x64 table prefixes. See EDK II MdePkg/Include/Uefi/UefiSpec.h. */
#if !defined(__x86_64__) || !defined(_WIN64)
#error Use a Windows x86_64 MinGW compiler for UEFI.
#endif
typedef uint64_t status_t;
typedef struct { uint16_t scan, character; } key_t_rev;
typedef struct {
    void *reset;
    status_t (*read)(void *,key_t_rev *);
    void *ready;
} rev_input;
typedef struct {
    void *reset;
    status_t (*write)(void *,const uint16_t *);
} rev_output;
typedef struct {
    uint8_t header[24];
    void *tpl[2], *pages[2];
    status_t (*map)(size_t *,void *,size_t *,size_t *,uint32_t *);
    void *pool[2], *event, *timer;
    status_t (*wait)(size_t,void **,size_t *);
    void *other[14];
    status_t (*exit_image)(void *,status_t,size_t,void *);
} rev_boot;
typedef struct {
    uint8_t header[24];
    void *vendor;
    uint32_t version, pad;
    void *in_handle;
    rev_input *input;
    void *out_handle;
    rev_output *output;
    void *err_handle, *error, *runtime;
    rev_boot *boot;
} rev_system;
_Static_assert(offsetof(rev_system,boot)==96 && offsetof(rev_boot,wait)==96 &&
               offsetof(rev_boot,exit_image)==216,"UEFI x64 layout");
static rev_system *system_table;
static void *image_handle;
static uint64_t memory_map[8192];
static const uint64_t efi_error=UINT64_C(1)<<63;
void rev_console_write(const char *p,size_t n) {
    uint16_t buf[128];
    while(n) {
        size_t used=0;
        while(n && used<126) {
            unsigned char c=(unsigned char)*p++; --n;
            if(c=='\n') buf[used++]='\r';
            buf[used++]=c>0 && c<128 ? c : '?';
        }
        buf[used]=0;
        system_table->output->write(system_table->output,buf);
    }
}
void rev_halt(int line,int col) {
    rev_put_i64(NULL,line); rev_console_write(":",1); rev_put_i64(NULL,col);
    rev_console_write("\n",1);
    system_table->boot->exit_image(image_handle,efi_error|21,0,NULL);
    for(;;) {}
}
int64_t fw_key(void) {
    rev_input *in=system_table->input;
    if(!in || !in->read || !in->ready) return -1;
    for(;;) {
        key_t_rev key;
        size_t index;
        void *event=in->ready;
        if(system_table->boot->wait(1,&event,&index)) return -1;
        status_t rc=in->read(in,&key);
        if(!rc) return key.character ? key.character : 65536+key.scan;
        if(rc!=(efi_error|6)) return -1;
    }
}
int64_t fw_free_mib(void) {
    size_t bytes=sizeof memory_map, key, stride;
    uint32_t version;
    if(system_table->boot->map(&bytes,memory_map,&key,&stride,&version) ||
       bytes>sizeof memory_map || stride<40 || stride%8 || bytes%stride) return -1;
    uint64_t pages=0;
    for(size_t i=0;i<bytes/8;i+=stride/8) {
        if((uint32_t)memory_map[i]==7 &&
           __builtin_add_overflow(pages,memory_map[i+3],&pages)) return -1;
    }
    return (int64_t)(pages/256);
}
void rev_entry(void);
/* Keep a relocation target even in tiny images with no other data pointers. */
static void (*volatile rev_startup)(void)=rev_entry;
status_t efi_main(void *handle,rev_system *sys) {
    if(!sys || !sys->boot || !sys->output || !sys->output->write) return efi_error|2;
    system_table=sys;
    image_handle=handle;
    rev_startup();
    return 0;
}
