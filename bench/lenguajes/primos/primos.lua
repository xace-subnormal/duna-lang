local function es_primo(n)
    if n < 2 then return false end
    if n % 2 == 0 then return n == 2 end
    local d = 3
    while d * d <= n do
        if n % d == 0 then return false end
        d = d + 2
    end
    return true
end
local c = 0
for n = 0, 3000000 - 1 do
    if es_primo(n) then c = c + 1 end
end
print(c)
