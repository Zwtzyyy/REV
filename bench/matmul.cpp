#include <cstdint>
#include <cstdio>
#include <vector>
using Mat = std::vector<double>;
static Mat make(int64_t n, double seed) {
    Mat m;
    for (int64_t i = 0; i < n; i++)
        for (int64_t j = 0; j < n; j++) m.push_back(seed * double(i - j) * double(i + j));
    return m;
}
static Mat multiply(const Mat &a, const Mat &b, int64_t n) {
    Mat c;
    for (int64_t i = 0; i < n * n; i++) c.push_back(0.0);
    for (int64_t i = 0; i < n; i++)
        for (int64_t k = 0; k < n; k++) {
            double x = a[i * n + k];
            for (int64_t j = 0; j < n; j++) c[i * n + j] += x * b[k * n + j];
        }
    return c;
}
int main() {
    const int64_t n = 1000;
    Mat c = multiply(make(n, 0.001), make(n, 0.002), n);
    printf("%lld\n", (long long)c[n * n / 2 + n / 2]);
}
