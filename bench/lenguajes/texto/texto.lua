local partes = {}
for i = 0, 3000000 - 1 do partes[i + 1] = string.format("%d", i) end
local s = table.concat(partes, ",")
local _, sietes = s:gsub("7", "")
print(string.format("%d %d", #s, sietes))
