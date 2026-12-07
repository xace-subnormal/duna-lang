local DT = 0.001
local cs = {{0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 10.0}, {1.0, 0.0, 0.0, 0.0, 3.0, 0.0, 0.1},
            {0.0, 2.0, 0.0, -2.2, 0.0, 0.1, 0.2}, {-3.0, 0.0, 0.5, 0.0, -1.8, 0.0, 0.05}}
local sqrt = math.sqrt
for _ = 1, 500000 do
    local nuevo = {}
    for i = 1, #cs do
        local c = cs[i]
        local ax, ay, az = 0.0, 0.0, 0.0
        for j = 1, #cs do
            if j ~= i then
                local o = cs[j]
                local dx, dy, dz = o[1] - c[1], o[2] - c[2], o[3] - c[3]
                local d2 = dx * dx + dy * dy + dz * dz + 0.01
                local f = o[7] / (d2 * sqrt(d2))
                ax, ay, az = ax + dx * f, ay + dy * f, az + dz * f
            end
        end
        local vx, vy, vz = c[4] + ax * DT, c[5] + ay * DT, c[6] + az * DT
        nuevo[i] = {c[1] + vx * DT, c[2] + vy * DT, c[3] + vz * DT, vx, vy, vz, c[7]}
    end
    cs = nuevo
end
local s = 0.0
for i = 1, #cs do s = s + (cs[i][1] + cs[i][2] + cs[i][3]) end
local v = s * 1000000.0
print(string.format("%d", v >= 0 and math.floor(v) or math.ceil(v)))
