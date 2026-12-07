local N = 300
local a, b, c = {}, {}, {}
for p = 0, N * N - 1 do
    local f, k = math.floor(p / N), p % N
    a[p + 1] = (f * k % 7 + 1) / 7.0
    b[p + 1] = ((f + 2 * k) % 5) / 5.0
end
for i = 0, N - 1 do
    for j = 0, N - 1 do
        local s = 0.0
        for k = 0, N - 1 do s = s + a[i * N + k + 1] * b[k * N + j + 1] end
        c[i * N + j + 1] = s
    end
end
local t = 0.0
for p = 1, N * N do t = t + c[p] end
print(string.format("%d", math.floor(t * 1000.0)))
