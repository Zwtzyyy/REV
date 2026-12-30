#include <cstdio>
#include <string>
#include <vector>

int main() {
    std::vector<std::string> names;
    for (int i = 0; i < 500000; ++i)
        names.push_back("track-" + std::to_string(i) + ".flac");
    long long total = 0;
    for (int i = 0; i < 24; ++i) {
        size_t bytes = names.size() - 1;
        for (const auto& name : names) bytes += name.size();
        std::string catalog;
        catalog.reserve(bytes);
        for (const auto& name : names) {
            if (!catalog.empty()) catalog += '\n';
            catalog += name;
        }
        total += catalog.size();
    }
    std::printf("%lld\n", total);
}
