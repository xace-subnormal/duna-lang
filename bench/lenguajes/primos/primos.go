package main

import "fmt"

func esPrimo(n int) bool {
	if n < 2 {
		return false
	}
	if n%2 == 0 {
		return n == 2
	}
	for d := 3; d*d <= n; d += 2 {
		if n%d == 0 {
			return false
		}
	}
	return true
}

func main() {
	c := 0
	for n := 0; n < 3000000; n++ {
		if esPrimo(n) {
			c++
		}
	}
	fmt.Println(c)
}
