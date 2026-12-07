package main

import "fmt"

const n = 300

func main() {
	a, b, c := make([]float64, n*n), make([]float64, n*n), make([]float64, n*n)
	for p := 0; p < n*n; p++ {
		a[p] = float64((p/n)*(p%n)%7+1) / 7.0
		b[p] = float64((p/n+2*(p%n))%5) / 5.0
	}
	for i := 0; i < n; i++ {
		for j := 0; j < n; j++ {
			s := 0.0
			for k := 0; k < n; k++ {
				s += a[i*n+k] * b[k*n+j]
			}
			c[i*n+j] = s
		}
	}
	t := 0.0
	for _, v := range c {
		t += v
	}
	fmt.Println(int64(t * 1000.0))
}
