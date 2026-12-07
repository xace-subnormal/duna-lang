package main

import (
	"fmt"
	"strconv"
	"strings"
)

func main() {
	partes := make([]string, 3000000)
	for i := range partes {
		partes[i] = strconv.Itoa(i)
	}
	s := strings.Join(partes, ",")
	fmt.Println(len(s), strings.Count(s, "7"))
}
