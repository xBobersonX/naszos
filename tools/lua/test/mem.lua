local x, i = {}, 0
local t = os.time()
local ok, e = pcall(function()
    while true do
        i = i + 1
        x[i] = string.rep("x", 1000000) .. i
        if i % 25 == 0 then print(i .. " MB", os.time() - t .. " s", os.clock()) end
    end
end)
print("pamiec:", ok, e, i, os.time() - t)
x = nil
collectgarbage()
print("po zwolnieniu dziala", #string.rep("y", 5000000))
