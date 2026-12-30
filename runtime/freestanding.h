/* No libc, allocator or OS. Hosts provide these two hooks. */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define REV_FN static inline __attribute__((unused))
#define REV_UNLIKELY(e) __builtin_expect(!!(e),0)
extern void rev_console_write(const char *, size_t);
extern __attribute__((noreturn)) void rev_halt(int, int);
static void rev_put(void *out, const char *s, int64_t n) {
    if (out || n < 0) rev_halt(0,0);
    rev_console_write(s,(size_t)n);
}
static void rev_put_u64(void *out, uint64_t n) {
    char text[20];
    int i=20;
    do { text[--i]=(char)('0'+n%10); n/=10; } while(n);
    rev_put(out,text+i,20-i);
}
static void rev_put_i64(void *out, int64_t n) {
    if(n<0) rev_put(out,"-",1);
    rev_put_u64(out,n<0 ? 0-(uint64_t)n : (uint64_t)n);
}
static void rev_put_bool(void *out, bool b) {
    if(b) rev_put(out,"true",4); else rev_put(out,"false",5);
}
static __attribute__((noreturn)) void rev_panic(const char *msg,int line,int col) {
    size_t n=0;
    while(msg[n]) n++;
    rev_console_write("REV panic: ",11);
    rev_console_write(msg,n);
    rev_console_write("\n",1);
    rev_halt(line,col);
}
REV_FN void rev_index(int64_t i,int64_t len,int line,int col) {
    if((uint64_t)i >= (uint64_t)len) rev_panic("array index out of bounds",line,col);
}
