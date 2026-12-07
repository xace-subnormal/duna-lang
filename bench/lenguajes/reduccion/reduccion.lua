local s = 0
for i = 0, 100000000 - 1 do s = s + i * 7919 % 1009 end
print(string.format("%d", s))
