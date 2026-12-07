package main

import (
	"fmt"
	"math"
)

type cuerpo struct{ x, y, z, vx, vy, vz, m float64 }

const dt = 0.001

func main() {
	cs := []cuerpo{{0, 0, 0, 0, 0, 0, 10}, {1, 0, 0, 0, 3, 0, 0.1}, {0, 2, 0, -2.2, 0, 0.1, 0.2}, {-3, 0, 0.5, 0, -1.8, 0, 0.05}}
	viejo := make([]cuerpo, len(cs))
	for paso := 0; paso < 500000; paso++ {
		copy(viejo, cs)
		for i, c := range viejo {
			ax, ay, az := 0.0, 0.0, 0.0
			for j, o := range viejo {
				if j == i {
					continue
				}
				dx, dy, dz := o.x-c.x, o.y-c.y, o.z-c.z
				d2 := dx*dx + dy*dy + dz*dz + 0.01
				f := o.m / (d2 * math.Sqrt(d2))
				ax += dx * f
				ay += dy * f
				az += dz * f
			}
			c.vx += ax * dt
			c.vy += ay * dt
			c.vz += az * dt
			c.x += c.vx * dt
			c.y += c.vy * dt
			c.z += c.vz * dt
			cs[i] = c
		}
	}
	s := 0.0
	for _, c := range cs {
		s += c.x + c.y + c.z
	}
	fmt.Println(int64(s * 1000000.0))
}
