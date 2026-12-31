local function point(cr, ci)
    local x, y, n = 0.0, 0.0, 0
    while n < 200 do
        if x * x + y * y > 4.0 then return n end
        local t = x * x - y * y + cr
        y = 2.0 * x * y + ci
        x = t
        n = n + 1
    end
    return n
end
local function mandel(size)
    local sum = 0
    for row = 0, size - 1 do for col = 0, size - 1 do
        sum = sum + point(col * 3.0 / size - 2.0, row * 2.0 / size - 1.0)
    end end
    return sum
end
print(mandel(800))
