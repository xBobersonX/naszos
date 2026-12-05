-- Dziennik: dopisuje linie do pliku i pokazuje caly plik.
-- Uruchom w NaszOS: lua /programy/dziennik.lua
local plik = "dziennik.txt"

io.write("Co dzisiaj zapisac? ")
local tekst = io.read() or ""

local f, blad = io.open(plik, "a")
if not f then
    print("Nie moge otworzyc pliku: " .. blad)
    os.exit(1)
end
f:write(os.date("%Y-%m-%d %H:%M:%S"), "  ", tekst, "\n")
f:close()

print("--- " .. plik .. " ---")
local nr = 0
for linia in io.lines(plik) do
    nr = nr + 1
    print(nr .. ". " .. linia)
end

local start = os.clock()
local suma = 0
for i = 1, 3000000 do suma = (suma + i * i) % 1000003 end
print(string.format("os.time = %d, obliczenia (%d) trwaly %.2f s procesora",
                    os.time(), suma, os.clock() - start))
