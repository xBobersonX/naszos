-- Zgadywanie liczby. Uruchom w NaszOS: lua /programy/zgadywanka.lua
local liczba = math.random(1, 100)
local proby = 0
print("Pomyslalem liczbe od 1 do 100. Zgadnij ja! (k = koniec)")
while true do
    io.write("Twoja liczba: ")
    local linia = io.read("l")
    if not linia or linia == "k" then
        print("To byla liczba " .. liczba .. ". Czesc!")
        break
    end
    local n = math.tointeger(tonumber(linia))
    if not n then
        print("Wpisz liczbe calkowita.")
    else
        proby = proby + 1
        if n < liczba then
            print("Za malo.")
        elseif n > liczba then
            print("Za duzo.")
        else
            print("Brawo! Trafiles w " .. proby .. " probach.")
            break
        end
    end
end
