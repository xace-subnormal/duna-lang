local mejor = 0
for i = 1, 1000000 - 1 do
    local n, k = i, 0
    while n ~= 1 do
        if n % 2 == 0 then n = math.floor(n / 2) else n = 3 * n + 1 end
        k = k + 1
    end
    local clave = k * 1000000 + i
    if clave > mejor then mejor = clave end
end
print(string.format("%d %d", mejor % 1000000, math.floor(mejor / 1000000)))
