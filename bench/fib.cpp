#include <cstdint>
#include <cstdio>
static int64_t fib(int64_t n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
// A varying argument, so the compiler cannot specialise for one constant.
int main() {
    int64_t total = 0;
    for (int64_t i = 0; i < 42; i++) total += fib(i);
    printf("%lld\n", (long long)total);
}
