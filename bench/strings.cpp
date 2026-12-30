#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
int main() {
    std::vector<std::string> words;
    for (int64_t i = 0; i < 3000000; i++) words.push_back("item number " + std::to_string(i));
    int64_t total = 0;
    for (auto &w : words) total += w.size();
    std::string all;
    for (auto &w : words) all += w;
    printf("%lld %lld\n", (long long)total, (long long)all.size());
}
