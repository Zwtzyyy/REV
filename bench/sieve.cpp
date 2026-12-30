#include <cstdint>
#include <cstdio>
#include <vector>
int main() {
    const int64_t n = 50000000;
    std::vector<uint8_t> composite;
    for (int64_t i = 0; i <= n; i++) composite.push_back(0);
    int64_t count = 0;
    for (int64_t i = 2; i <= n; i++) {
        if (composite[i]) continue;
        count++;
        for (int64_t j = i * i; j <= n; j += i) composite[j] = 1;
    }
    printf("%lld\n", (long long)count);
}
