#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>
struct Body { double x, y, z, vx, vy, vz, mass; };
static double energy(const std::vector<Body> &bodies) {
    double e = 0;
    int64_t n = bodies.size();
    for (int64_t i = 0; i < n; i++) {
        Body b = bodies[i];
        e += 0.5 * b.mass * (b.vx * b.vx + b.vy * b.vy + b.vz * b.vz);
        for (int64_t j = i + 1; j < n; j++) {
            double dx = b.x - bodies[j].x, dy = b.y - bodies[j].y, dz = b.z - bodies[j].z;
            e -= b.mass * bodies[j].mass / std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    }
    return e;
}
static void advance(std::vector<Body> &bodies, double dt) {
    int64_t n = bodies.size();
    for (int64_t i = 0; i < n; i++)
        for (int64_t j = i + 1; j < n; j++) {
            double dx = bodies[i].x - bodies[j].x, dy = bodies[i].y - bodies[j].y, dz = bodies[i].z - bodies[j].z;
            double d2 = dx * dx + dy * dy + dz * dz;
            double mag = dt / (d2 * std::sqrt(d2));
            double mi = bodies[i].mass * mag, mj = bodies[j].mass * mag;
            bodies[i].vx -= dx * mj; bodies[i].vy -= dy * mj; bodies[i].vz -= dz * mj;
            bodies[j].vx += dx * mi; bodies[j].vy += dy * mi; bodies[j].vz += dz * mi;
        }
    for (int64_t i = 0; i < n; i++) {
        bodies[i].x += dt * bodies[i].vx; bodies[i].y += dt * bodies[i].vy; bodies[i].z += dt * bodies[i].vz;
    }
}
int main() {
    std::vector<Body> bodies = {
        {0, 0, 0, 0, 0, 0, 39.5},
        {4.84, -1.16, -0.10, 0.6, 2.8, -0.02, 0.037},
        {8.34, 4.12, -0.4, -1.01, 1.8, 0.008, 0.011},
        {12.89, -15.11, -0.22, 1.08, 0.86, -0.01, 0.0017},
        {15.37, -25.9, 0.179, 0.97, 0.59, -0.034, 0.002}};
    for (int i = 0; i < 10000000; i++) advance(bodies, 0.001);
    printf("%.17g\n", energy(bodies));
}
