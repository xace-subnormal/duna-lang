package main

import "fmt"

func main() {
	s := 0
	for i := 0; i < 100000000; i++ {
		s += i * 7919 % 1009
	}
	fmt.Println(s)
}
