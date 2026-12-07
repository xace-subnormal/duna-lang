local ANCHO, ALTO, VUELTAS = 800, 600, 256
local total = 0
for y = 0, ALTO - 1 do
    for x = 0, ANCHO - 1 do
        local cr, ci = -2.0 + 3.0 * x / ANCHO, -1.0 + 2.0 * y / ALTO
        local zr, zi, k = 0.0, 0.0, 0
        while k < VUELTAS and zr * zr + zi * zi <= 4.0 do
            zr, zi = zr * zr - zi * zi + cr, 2.0 * zr * zi + ci
            k = k + 1
        end
        total = total + k
    end
end
print(total)
