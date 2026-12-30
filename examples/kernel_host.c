/* Hosted test adapter for kernel.rev. Replace these hooks with platform code. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

void rev_entry(void);
int64_t platform_page_count(void) { return 1024; }
void rev_console_write(const char *p, size_t n) { fwrite(p, 1, n, stdout); }
_Noreturn void rev_halt(int line, int column) {
    fprintf(stderr, "Halted at %d:%d\n", line, column);
    exit(101);
}
int main(void) {
    rev_entry();
    return 0;
}
