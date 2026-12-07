// Ordenar 10 millones de enteros y 1 millón de strings, con slices.Sort.
package main

import (
	"fmt"
	"slices"
)

func azar(i int64) int64 {
	z := uint64(i)*0x9E3779B97F4A7C15 + 0x632BE59BD9B4E5B
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9
	z = (z ^ (z >> 27)) * 0x94D049BB133111EB
	return int64(z ^ (z >> 31))
}

func main() {
	n := int64(10_000_000)
	xs := make([]int64, n)
	for i := range xs {
		xs[i] = azar(int64(i))
	}
	slices.Sort(xs)
	fmt.Println(xs[0], xs[n/2], xs[n-1])
	m := 1_000_000
	ss := make([]string, m)
	for i := range ss {
		ss[i] = fmt.Sprintf("k%d", (azar(int64(i)+n)&0xFFFFFFFF)%1000000000)
	}
	slices.Sort(ss)
	fmt.Println(ss[0], ss[m/2], ss[m-1])
}
