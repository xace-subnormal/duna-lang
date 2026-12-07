package main

import "fmt"

func main() {
	mejor := 0
	for i := 1; i < 1000000; i++ {
		n, k := i, 0
		for n != 1 {
			if n%2 == 0 {
				n /= 2
			} else {
				n = 3*n + 1
			}
			k++
		}
		if clave := k*1000000 + i; clave > mejor {
			mejor = clave
		}
	}
	fmt.Println(mejor%1000000, mejor/1000000)
}
