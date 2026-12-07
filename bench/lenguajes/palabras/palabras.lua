local cuenta, distintas = {}, 0
local x = 42
for _ = 1, 2000000 do
    x = x * 48271 % 2147483647
    local w = "w" .. string.format("%d", x % 50000)
    local c = cuenta[w]
    if c then cuenta[w] = c + 1 else cuenta[w] = 1; distintas = distintas + 1 end
end
local mayor = 0
for _, c in pairs(cuenta) do if c > mayor then mayor = c end end
print(string.format("%d %d %d", distintas, mayor, cuenta["w777"] or 0))
