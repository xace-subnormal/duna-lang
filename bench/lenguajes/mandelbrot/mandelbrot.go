package main

import "fmt"

const ancho, alto, vueltas = 800, 600, 256

func main() {
	total := 0
	for y := 0; y < alto; y++ {
		for x := 0; x < ancho; x++ {
			cr := -2.0 + 3.0*float64(x)/float64(ancho)
			ci := -1.0 + 2.0*float64(y)/float64(alto)
			zr, zi, k := 0.0, 0.0, 0
			for k < vueltas && zr*zr+zi*zi <= 4.0 {
				t := zr*zr - zi*zi + cr
				zi = 2.0*zr*zi + ci
				zr = t
				k++
			}
			total += k
		}
	}
	fmt.Println(total)
}
