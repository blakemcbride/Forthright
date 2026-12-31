local function build(n)
    local parts = {}
    for i = 0, n - 1 do parts[#parts + 1] = "item " .. tostring(i) end
    return table.concat(parts, ",")
end
local t = 0
for k = 1, 10 do t = t + #build(200000) end
print(t)
