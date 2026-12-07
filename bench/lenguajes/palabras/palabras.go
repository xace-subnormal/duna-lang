package main

import (
	"fmt"
	"strconv"
)

func main() {
	cuenta := map[string]int{}
	x := 42
	for i := 0; i < 2000000; i++ {
		x = x * 48271 % 2147483647
		cuenta["w"+strconv.Itoa(x%50000)]++
	}
	mayor := 0
	for _, c := range cuenta {
		if c > mayor {
			mayor = c
		}
	}
	fmt.Println(len(cuenta), mayor, cuenta["w777"])
}
