#include <math.h>
#include <stdio.h>
typedef struct { double x, y, z, vx, vy, vz, m; } Cuerpo;
enum { N = 4 };
#define DT 0.001
int main(void) {
    Cuerpo cs[N] = {{0, 0, 0, 0, 0, 0, 10}, {1, 0, 0, 0, 3, 0, 0.1}, {0, 2, 0, -2.2, 0, 0.1, 0.2}, {-3, 0, 0.5, 0, -1.8, 0, 0.05}};
    for (int paso = 0; paso < 500000; paso++) {
        Cuerpo nuevo[N];
        for (int i = 0; i < N; i++) {
            Cuerpo c = cs[i];
            double ax = 0, ay = 0, az = 0;
            for (int j = 0; j < N; j++) {
                if (j == i) continue;
                double dx = cs[j].x - c.x, dy = cs[j].y - c.y, dz = cs[j].z - c.z;
                double d2 = dx * dx + dy * dy + dz * dz + 0.01;
                double f = cs[j].m / (d2 * sqrt(d2));
                ax += dx * f; ay += dy * f; az += dz * f;
            }
            c.vx += ax * DT; c.vy += ay * DT; c.vz += az * DT;
            c.x += c.vx * DT; c.y += c.vy * DT; c.z += c.vz * DT;
            nuevo[i] = c;
        }
        for (int i = 0; i < N; i++) cs[i] = nuevo[i];
    }
    double s = 0;
    for (int i = 0; i < N; i++) s += cs[i].x + cs[i].y + cs[i].z;
    printf("%ld\n", (long)(s * 1000000.0));
    return 0;
}
