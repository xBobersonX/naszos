Cześć! Kontynuujemy projekt **NaszOS** – własny system operacyjny pisany od zera w C, uruchamiany w QEMU na Windows 11. Projekt to repozytorium git, wysyłane na GitHub: https://github.com/xBobersonX/naszos (gałąź `main`; commity i push tylko na moją prośbę).

## Jak ze mną rozmawiać
- Piszę po polsku. **Każde wyjaśnienie ma dwie części**: najpierw „po ludzku” – prosto, obrazowo – a potem część techniczną.
- Komentarze w kodzie po polsku, **bez polskich znaków** (ASCII), w stylu istniejącego kodu.
- Zanim odpalisz QEMU dla mnie: sprawdź, czy ekran Windowsa nie jest zablokowany (proces na pierwszym planie nie może być `LockApp`). Nie rób zrzutów mojego prawdziwego pulpitu.

## Co już jest (NaszOS 3.0, x86-64)
- Jądro 64-bitowe (Multiboot → long mode), stronicowanie 4-poziomowe, programy użytkownika w ring 3 (ELF64 pod `0x8000000000`, `int 0x80`), wątki kooperacyjne (wątki jądra NIE są wywłaszczane – długie obliczenia muszą wołać `thread_yield()`).
- Pulpit z oknami, Terminal, Pliki, Notatnik, Kalendarz, Snake, **Pianino**, Ustawienia.
- Dźwięk: karta AC'97 + mikser (`ac97.c`, `audio.c`), komendy `graj plik.wav`, `melodia`.
- Sieć: RTL8139, własny TCP/IP, DHCP, DNS, NTP (zegar z internetu), komendy `ping`, `dns`, `www`, `pobierz`, `czas`.
- **HTTPS**: własny TLS 1.3 (`crypto.c`: SHA-256/HMAC/HKDF/X25519/ChaCha20-Poly1305/AES-GCM; `tls.c`). Certyfikaty NIE są sprawdzane. Plan B: FrogFind.
- **Przeglądarka** (`browser.c`) z własnym silnikiem:
  - `dom.c` – parser HTML → drzewo DOM (pamięć z areny `arena.c`, zwalniana ze stroną),
  - `css.c` – arkusze (`<style>`, `<link>`, `style=""`), selektory, kaskada, `var()`, `@media`, ~70 właściwości, flexbox,
  - `layout.c` – model pudełkowy, linie z linią bazową, floaty, tabele, listy, flex → lista rysowania (`struct dl_item`),
  - `image.c` – GIF, PNG (własny DEFLATE), JPEG (baseline + progresywny),
  - czcionki DejaVu wygładzane (`font.c`, `font_data.c` generowane przez `tools/make_font.py`), UTF-8 (`utf8.c`).
  - Strona główna Wikipedii wygląda już bardzo podobnie jak w Chrome.
- **JavaScript** (zrobione w poprzednim czacie – szczegóły niżej).

## Budowanie, uruchamianie, testy
- Narzędzia: LLVM w `C:\Program Files\LLVM\bin` (clang, ld.lld, llvm-objcopy – nie ma ich w PATH narzędzia PowerShell), QEMU w `C:\Program Files\qemu`.
- `.\build.ps1` – buduje; `.\build.ps1 -Run` – uruchamia na pełnym ekranie (6 GB RAM, sieć, AC'97, dysk `disk.img` 64 MB).
- Build traktuje każde ostrzeżenie kompilatora jako błąd (ErrorActionPreference Stop) – kod musi się kompilować bez ostrzeżeń.
- Skrypty testowe w `tools\test` (bez okna, sterowane przez monitor QEMU):
  - `vgadump.ps1 -Disk tools\test\test.img -Keys @(...) -Extra "..."` – tryb tekstowy, wypisuje ekran,
  - `shot.ps1 -Disk ... -Res 1920x1200 -Png plik.png -Keys @('at:63,145','dbl', ...) -Extra "-m 2G -netdev user,id=n0 -device rtl8139,netdev=n0"` – zrzut pulpitu (ikona Przeglądarki: podwójny klik w `at:63,145`; tokeny: `at:X,Y`, `click`, `dbl`, `wheel:-1`, `sleepN`, nazwy klawiszy QEMU),
  - `keys.ps1 -Text "adres`n"` – zamienia tekst na klawisze,
  - `tools\test\www` – strony testowe (CSS, obrazki); serwer: `python -m http.server 8000 --bind 127.0.0.1` w tym folderze, w NaszOS adres `10.0.2.2:8000/...`.
  - Diagnostyka: w QEMU `-debugcon file:debug.txt` + `outb(0xE9, znak)` w kodzie.

## Pułapki, na które już wpadliśmy
- Narzędzie Bash „zjada” podwójne ukośniki (`\\` → `\`) w komendach – przy edycji plików z `'\0'`, `'\n'`, `'\t'` do C przez Pythona powstają prawdziwe znaki NUL/tab. Edytuj narzędziem Edit/Write albo skryptem .py zapisanym przez Write; po edycjach sprawdzaj, czy w `src` nie ma bajtów `\x00` ani `\r`.
- Python na Windows zapisuje CRLF – używaj `open(..., newline='\n')`.
- Stos jądra i wątków: 256 KB; układ strony jest rekurencyjny. JS ma własny stos 8 MB.
- Nazwa klawisza Backspace w QEMU to `backspace` (nie `backspc`). W `shot.ps1` `wheel:-1` przewija stronę w dół.
- W testach klikania pamiętaj, że strona przesuwa się po zmianach DOM (np. dodaniu pozycji listy) – najpierw zrzut, potem współrzędne.
- Dwie karty PCI mogą dzielić IRQ – `interrupt_register` wspiera kilka funkcji na jedno przerwanie, każda sprawdza swoje urządzenie.

## ZROBIONE: JavaScript w przeglądarce (poprzedni czat)
Przeglądarka wykonuje skrypty stron (`<script>` wbudowane i z `src=`). Silnik ok. 16 tys. linii C.

**Jądro – liczby zmiennoprzecinkowe**: `boot.S` włącza SSE (CR0.EM=0, MP=1, CR4.OSFXSR|OSXMMEXCPT, `fninit`); `thread.c` ma 512 B `fpu[]` na wątek, `fxsave`/`fxrstor` wokół `context_switch`, nowy wątek `fninit`+`ldmxcsr`. W `build.ps1` tylko pliki `js_*.c` są kompilowane bez `-mno-sse`. Interfejs `js.h` nie przekazuje `double`.

**Pliki silnika** (`src/`):
- `js.h` – API dla przeglądarki/terminala; `js_int.h` – wnętrze (wartość `jv` 16 B, `jstr` UTF-16, `jobj`, środowiska, AST).
- `js_lex.c` + `js_lex.h` – tokeny, ASI, szablony, regexy, komentarze `<!--`.
- `js_parse.c` – AST (zejście rekurencyjne): let/const, strzałki, klasy (pola, `#prywatne`, static, extends/super), destrukturyzacja, spread/rest, `?.`, `??`, `**`, szablony i tagged templates, etykiety. Brak: generatory, moduły (dają SyntaxError). async/await – patrz niżej.
- `js_eval.c` – interpreter drzewiasty; wyjątki przez `js_setjmp/js_longjmp` (`js_asm.S`), własny stos 8 MB (`js_on_stack`), kontrola głębokości (rsp), limit czasu (`js_step` → `js_check_time`: `thread_yield` co 30 ms, przerwanie po 8 s skrypt / 3 s zdarzenie), `js_protect`.
- `js_gc.c` – pamięć JS ze sprzątaniem (GC): konserwatywny mark-and-sweep (jak Boehm). Strony 4 KB z segmentów 1 MB, 22 klasy rozmiarów do 2 KB, większe bloki osobno z `kmalloc`. `js_alloc` = może mieć wskaźniki, `js_alloc_raw` = same bajty (nie przeglądane), teksty `jstr` (GK_STR) – przeglądany tylko nagłówek. Korzenie: cała struktura `rt`, rejestry, stos JS i stosy korutyn (`js_coro_sps/js_coro_stacks`), cała arena DOM (`arena_scan`), `rt->timer_pin`/`rt->net_pin`. Stos wątku przeglądarki NIE jest przeglądany – coś trzymanego tylko tam (poza `js_protect`) trzeba wpisać do `rt`. Sprzątanie startuje w `js_alloc`, gdy przybyło max(8 MB, żywe), tylko na stosie JS. Puste segmenty ponad 2 wracają do `kmalloc`.
- `js_core.c` – teksty (doklejanie bez kopiowania), atomy, właściwości z tablicą mieszającą, konwersje, błędy.
- `js_num.c` – najkrótszy zapis liczb (Burger–Dybvig na dużych liczbach), dokładny strtod, toFixed/toPrecision, sin/cos/tan/exp/log/atan z fdlibm.
- `js_lib.c` / `js_lib2.c` – Object, Function, Array, String, Number, Boolean, Math, JSON, Date (czas polski, `toLocale*String('pl-PL')`), Error*, Map/Set (z hashowaniem), Promise + mikrozadania, Symbol (uproszczony: teksty `@@...`), console, performance.
- `js_regex.c` – wyrażenia regularne (nawroty na własnym stosie, grupy nazwane, lookahead/lookbehind, flagi gimsuy) + replace/match/matchAll/search/split.
- `js_dom.c` – DOM (document, Node/Element/Text, classList, style, dataset, innerHTML/outerHTML, querySelector przez `css_sel_parse`), zdarzenia (capture/target/bubbling, `onclick` z atrybutów, once, preventDefault), timery i requestAnimationFrame, window/location/navigator/history/localStorage (w pamięci)/cookie, alert/confirm/prompt, pisanie w polach `<input>`, publiczne API (`js_new`, `js_run_script`, `js_click`, `js_key`, `js_timers`...).
- `shell_js.c` – komenda terminala `js` (`js 2+2`, `js plik.js`, samo `js` = tryb interaktywny).

**Zmiany w istniejących plikach**:
- `dom.c/h` – węzły `<script>` w drzewie i lista `d->scripts`; `dom_parse_scripts()` wykonuje skrypt w chwili, gdy parser na niego trafi; `dom_parse_fragment()` (innerHTML); funkcje zmiany drzewa; `<noscript>` pomijany przy włączonym JS; pole `js` i `script_done` w węźle.
- `css.c/h` – API selektorów (`css_sel_parse/match`), selektory `+ ~ :not() :nth-child() :nth-last-child :only-child :first/last-of-type :empty`; style używane ponownie przy przeliczaniu; `position` (relative/absolute/fixed) + `top/right/bottom/left/inset`, `transform: translate`, `opacity: 0` = ukryte, `white-space: pre-line`, `line-through`; domyślne marginesy 0 (wcześniej błędnie `auto` – elementy z szerokością były centrowane).
- `layout.c/h` – `dl_item.node` (który element narysowano – do kliknięć), układanie elementów absolute/fixed (względem przodka z `position`), przesunięcia relative i translate.
- `browser.c` – skrypty w wątku ładowania (z `src=` przez `http_get`), potem JS pod opieką okna: kliknięcia, klawisze (strony z grami dostają litery i strzałki), timery w `browser_tick`, po zmianach DOM `css_compute` + nowy układ, okienko `alert`, `console.log` na pasku stanu i porcie 0xE9, obrazki dodane przez skrypt, wbudowana strona **`naszos:js`** (licznik, kolory, zegar, kalkulator, wąż).
- `shell.c/h` – komenda `js`, `shell_read_line()`.

**Testy**:
- `tools/jstest` – ten sam kod jako program dla Windows (atrapy jądra w `shim.c`/`stubs.c`, import kernel32 przez `llvm-dlltool`). Budowanie: `sh tools/jstest/build.sh` (Git Bash). Uruchamianie: `tools/jstest/jstest.exe plik.js`, `jstest.exe strona.html` (DOM + CSS + układ + timery 2 s), `jstest.exe -e "kod"`, `-mem` (pamięć JS: żywe/najwięcej/liczba sprzątań), `-gc N` (sprzątanie co N alokacji – szuka pominiętych korzeni; `-gc 3` przechodzi wszystkie testy).
- Zestawy w `tools/jstest/tests`: `t1_basics.js` (147), `t2_functions.js` (78), `t3_library.js` (176), `t4_async.js` (kolejność Promise/timerów), `t5_dom.html` (70), `t6_canvas.html` (89), `t7_fetch.html` (40), `t8_await.js` (35), `t11_gc.js` (9, sprzątanie) – wszystkie przechodzą.
- Strony w `tools\test\www`: `js_licznik.html` (+ `js_licznik.js`, `js_styl.css`), `pozycje.html` – sprawdzone w QEMU przez serwer `10.0.2.2:8000`.
- Prawdziwe strony sprawdzone w QEMU: Google (wyniki, 15 skryptów), Wikipedia (strona główna), example.com, 68k.news, info.cern.ch.

## ZROBIONE: `<canvas>` (kontekst 2d)
- `src/js_canvas.c` – cały kontekst 2d (kompilowany z SSE jak inne `js_*.c`). Piksele płótna: `struct dom_canvas` w `dom.h` (0xAARRGGBB bez mnożenia przez alfę, `kmalloc`, zwalniane w `dom_free`), `node->canvas`, tworzone przez `dom_canvas_sync()` z atrybutów width/height (domyślnie 300x150).
- Rysowanie: ścieżka w pikselach płótna (punkty przeliczane macierzą przy dodawaniu), wypełnianie scanline z 4 podwierszami i dokładnym pokryciem w poziomie (wygładzanie), nonzero/evenodd. Stroke = wielokąty (prostokąt na odcinek + miter/round/bevel + butt/round/square), wszystkie skierowane w tę samą stronę i wypełniane nonzero. Gradienty przez tablicę 256 kolorów. `clip()` = maski bajtowe, jedna na poziom `save()`. Tekst = bitmapy DejaVu (`font_glyph()` w `font.h`) próbkowane dwuliniowo przez odwrotną macierz (działa obrót i skala).
- Bufory robocze w kontekście są używane ponownie (`grow()`), żeby animacje nie zjadały pamięci JS (mniej śmieci dla GC). `getImageData` tworzy zwykłą tablicę JS (16 B na liczbę) – duże i częste wywołania sporo kosztują.
- Układ: `DL_CANVAS` w `layout.h`; `<canvas>` i `<img>` jako blok/float/flex-item idą przez `layout_box` → `replaced_atom` (wcześniej obrazki z `display:block` i `float` były niewidoczne!). Przeglądarka: `gfx_blit_alpha()` w `gfx.c`; `doc->canvas_gen` rośnie po każdym rysowaniu → `js_changes()` odświeża okno.
- Obrazki dla `drawImage`: `host.image` (`b_image` w `browser.c`); `dom_doc.image_nodes[]` + `js_image_done()` dają `img.onload`/`onerror` (z `poll_images`). `img.complete`, `naturalWidth/Height`. `offsetX/offsetY` w zdarzeniach myszy są teraz względem klikniętego elementu.
- Testy: `tools/jstest/tests/t6_canvas.html` (89 sprawdzeń pikseli przez getImageData), `jstest.exe -canvas plik.bmp strona.html` zapisuje płótno do BMP. Strona `tools/test/www/canvas.html` (rysunek, animowana piłka, kółka w miejscu kliknięć, zdjęcie przez drawImage) – sprawdzona w QEMU.
- Brakuje: cieni, `setLineDash` (ignorowane), `createPattern` (null), `Path2D`, `toDataURL` (zwraca "data:,"), `isPointInStroke` (false), WebGL. Tryby mieszania typu multiply/screen rysują jak source-over.

## ZROBIONE: `fetch` i `XMLHttpRequest`
- `src/js_net.c`: `fetch` tylko dopisuje zapytanie do `rt->net[]` (max 64) i zwraca Promise. Przeglądarka (`poll_fetch` w `browser.c`, wołane z `browser_tick`) bierze je przez `js_take_request`, pobiera w wątku `fetch_thread` przez `http_request` i oddaje przez `js_request_done` → `Response` (`text/json/arrayBuffer/clone`, `headers.get/has/forEach/entries`, `ok/status/statusText/url`) albo zdarzenia XHR (`readystatechange` 1-4, `load/error/abort/loadend`, `responseType: "json"`, `getResponseHeader`).
- Jedno zapytanie naraz na okno (sieć i tak ma `net_lock`). Zmiana strony / zamknięcie okna: `cancel_fetch` – wątek sprząta sam, odpowiedź nie trafia do nowego świata JS.
- `src/http.c`: `http_request(url, &http_req{method, headers, body}, ...)` – POST/PUT itd., `Content-Length`, przekierowania 301/302/303 → GET; `http_get` to teraz jego nakładka. `http_header()` czyta nagłówek odpowiedzi.
- Nagłówki z JS są czyszczone z `\r\n` (żeby skrypt nie wstrzyknął własnych). Brak sprawdzania CORS i ciasteczek w fetch. Treść odpowiedzi traktowana jako UTF-8 (pliki binarne się psują).
- jstest: `serve_requests()` w `tools/jstest/main.c` – adresy `.../echo` (odsyła metodę|nagłówki|treść), `.../fail` (błąd sieci), reszta = pliki obok strony. Test `t7_fetch.html` (36 sprawdzeń). Strona `tools/test/www/fetch.html` sprawdzona w QEMU (lokalny JSON, XHR, 404, https://example.com).
- Uwaga przy testach w QEMU: pierwszy podwójny klik po starcie czasem ginie – najpierw otwórz Terminal (`at:63,45`, `dbl`), potem Przeglądarkę.

## ZROBIONE: `async` / `await`
- `src/js_async.c`: każde wywołanie funkcji async to korutyna z **własnym stosem C** (1 MB, kmalloc, pula 8 zwolnionych stosów, max 400 czekających naraz). Start przez `js_on_stack`, przełączanie przez `js_setjmp/js_longjmp`. `await` = `.then(wznów, wznów-z-błędem)` na obietnicy + uśpienie; mikrozadanie budzi korutynę (`co_react` → `coro_resume`). Koniec ciała → resolve/reject obietnicy wyniku.
- Na czas działania korutyny podmieniane są: `rt->catch_top`, `stack_limit` (zapas 128 KB → RangeError ok. 650 poziomów rekurencji wewnątrz async), `depth`, `line`, `ret`, `label`, `cur_coro`. Przerwanie (czas/pamięć) w korutynie idzie dalej do wznawiającego (`CO_ABORT`). `js_free` zwalnia stosy także uśpionych korutyn.
- Parser: `async function` (deklaracje i wyrażenia), `async x =>`, `async (...) =>` (zaglądanie za nawias), metody async w obiektach i klasach (też `static`), `for await (x of tablica)`, `await` jako operator tylko w funkcji async (poza nią zwykła nazwa; `await coś` poza async = SyntaxError). `new` na funkcji async = TypeError.
- Odrzucone obietnice bez `.catch` → w konsoli „Uncaught (in promise) …” (`js_report_unhandled`, po mikrozadaniach w `protect_inner`).
- Testy: `t8_await.js` (35 sprawdzeń), w `t7_fetch.html` dodane `await fetch` (razem 40). Demo `tools/test/www/async.html` (sprawdzone w jstest; w QEMU jeszcze nie – ekran był zablokowany).
- Brak: generatorów async (`async function*`), `Symbol.asyncIterator` (for await iteruje zwykłą iteracją i czeka na każdy element).

## ZROBIONE: `border-radius` i `box-shadow`
- `css.c`: `border-radius` (1–4 wartości, px/em/%, część po `/` pomijana), `border-*-*-radius`, `box-shadow` (pierwszy cień z listy; `inset` pomijany; kolor z przezroczystością – `parse_color` zapisuje alfę w `color_alpha`). W `struct style`: `radius[4]`, `shadow{x,y,blur,spread,color,alpha}`.
- `layout.c`: tło pudełka (`DL_RECT`) dostaje `rad[4]`; cień to `DL_SHADOW` przed tłem (`ext` = rozmycie, rozszerzenie, przesunięcie x/y); zaokrąglona ramka to jeden `DL_RING` (kolor pierwszej niezerowej krawędzi). `<img>` z `border-radius` → `DL_IMAGE` z `rad` (okrągłe awatary). Procent liczony od krótszego boku, max połowa.
- `gfx.c`: `gfx_fill_round`, `gfx_ring_round`, `gfx_blit_round`, `gfx_shadow` – liczby całkowite w 1/16 px, wygładzone brzegi (pokrycie 0..256), cień = odległość od zaokrąglonego prostokąta + smoothstep na ±blur, nie rysowany pod pudełkiem.
- Nie działa: zaokrąglenie teł elementów `inline` (np. `<span>` bez inline-block), `overflow:hidden` + radius (przycinanie dzieci), wiele cieni, cień `inset`, rogi eliptyczne.
- jstest: nowa opcja `-render out.bmp strona.html` (gfx.c wkompilowany, `gfx_use_buffer`) – rysuje stronę bez QEMU. Demo `tools/test/www/rogi.html` sprawdzone tak; w QEMU jeszcze nie (ekran był zablokowany).

## ZROBIONE: poprawki pod prawdziwe strony (Dynatrace, Datadog)
- Plan ustalony z użytkownikiem (wywiad): 1) błąd `e.next` ✔, 2) SVG (`<svg>` w stronie i `<img src=.svg>`), 3) pole wyszukiwania Google (wartość ustawiona przez stronę, prawy panel), 4) kopiowanie tekstu (zaznaczanie myszą, dwuklik = słowo, Ctrl+C/V do paska adresu, Notatnika, Terminala), 5) boczne przyciski myszy Wstecz/Dalej. Później: szybkość, pobieranie plików, ciemny motyw, SVG w tle CSS.
- Iteratory: `JC_ITER` (`js_make_iter` w `js_lib2.c`) – `values/keys/entries` tablic, Map, Set i iterator napisu mają `next()`; `iterator_proto` z `[Symbol.iterator]() { return this }`. Szybka ścieżka w `js_iterate_to_array`.
- Generatory (`function*`, metody `*m()`, `yield`, `yield*`, `next/return/throw`) na korutynach z `js_async.c`: stos 384 KB przydzielany przy pierwszym `next()`, pula 8 stosów, max 1000 niedokończonych. `return()` rzuca znacznik `rt->gen_token`, który `exec_try` przepuszcza przez `finally` z pominięciem `catch`. `for...of` po generatorze idzie krok po kroku (`exec_forof_gen`), `break` zamyka generator. Test `t9_generators.js` (27).
- HTTP: `Accept-Encoding: gzip` + rozpakowanie (`gunzip_body` w `http.c`, `inflate_raw` z `image.c`) – Datadog wysyła CSS zawsze w gzip. Limit odpowiedzi 2 → 16 MiB (paczki JS po 2+ MB były ucinane).
- DOM: `a.protocol/host/hostname/port/pathname/search/hash/origin` (axios parsuje tak adresy), `href` zachowuje `#kotwicę`; `customElements` (`define/get/whenDefined/upgrade`, bez ożywiania elementów).
- Debug w QEMU: konsola JS idzie na port 0xE9 – `-debugcon file:dbg.log` pokazuje pełne komunikaty (pasek stanu je ucina). Kopia `shot.ps1` bez `Stop-Process` pozwala robić zrzuty, nie zamykając NaszOS użytkownika.

**Czego jeszcze nie ma / znane problemy** (JavaScript):
- GC: bloki > 2 KB idą przez `kmalloc` jądra (first-fit po całej liście) – przy bardzo wielu dużych tablicach może to zwalniać; ewentualnie dodać średnie bloki (ciągi stron w segmencie).
- Ciężkie aplikacje (np. dynatrace.com – 2 MB kodu Vue) po naprawie składni przekraczają limit czasu i 256 MB pamięci: interpreter jest za wolny (pamięć ma już GC i indeks zmiennych). To zadanie „szybkość” (odłożone przez użytkownika).
- `Math.pow` z ułamkowym wykładnikiem może różnić się od Chrome na ostatniej cyfrze.
- Litery spoza czcionki (chińskie, arabskie, część ikon) jako „?”.
- Nagłówek artykułów Wikipedii (link „Przejdź do zawartości”, pusta przestrzeń, spis treści na całą szerokość) – nie wynika z JS, pozycjonowania ani marginesów; niesprawdzone, czy to nowe selektory CSS, czy było tak zawsze.
- Mini-gry w `tools\test\www` nie robiliśmy (gra jest na `naszos:js`).

## NASTĘPNE: SVG (krok 2 planu) – ustalenia przed startem
- `dom.c` (ok. linia 530): `T_SVG` jest teraz pomijane w całości (`raw_until`) – trzeba zrobić z niego zwykły element z dziećmi (`<path/>` itp. – `self_closing` już działa). Uwaga: `<title>` i `<style>` w środku SVG mają specjalną obsługę (tytuł strony, CSS strony).
- Domyślny CSS (`css.c` ok. linia 679) ma `svg{display:none}` – usunąć; w `layout.c` dodać `T_SVG` do `is_replaced()` i rozmiar (atrybuty width/height albo viewBox, jak `dom_canvas_dims`).
- Rysowanie: rasteryzator z `js_canvas.c` (ścieżki, krzywe, łuki `add_ellipse`, `fill_edges`, `stroke_path`, gradienty `build_lut`). Jedyne zależności od JS: `grow()` (pamięć z areny – dla `rt == NULL` użyć kmalloc/kfree), `js_step(rt)` w `raster()` i `changed(rt)` – osłonić `if (rt)`. Potem małe API w C (c2d_new/move/line/cubic/quad/ellipse/fill/stroke) dla nowego `svg.c` (dodać do listy plików z SSE w `build.ps1`, bo liczy na double).
- Style: dodać do `struct style` pola fill/stroke/stroke-width (ustawione przez CSS – wtedy wygrywa nad atrybutem), dziedziczenie robi sam renderer; `currentColor` = `st->color`.
- `<img src=.svg>`: `image_decode` (image.c) zwraca teraz `IMG_EFORMAT`; obrazki są RGB bez alfy (przezroczystość → białe tło), więc logo SVG na ciemnym tle będzie miało białe tło, chyba że dodamy alfę do `struct image`.

**SVG a1 ZROBIONE:** `<svg>` jest w DOM z dziecmi (dom.c), element zastepowany (layout.c, rozmiar z width/height/viewBox),
rysowany w `src/js_svg.c` przez API `c2d_*` z js_canvas.c (`grow` z rt=0 uzywa kmalloc/kfree) na `n->canvas`,
pokazywany jako DL_CANVAS (browser.c i jstest `-render`). Umie: rect (rx/ry), circle, ellipse, line, polyline,
polygon, g/a, fill/stroke/stroke-width/opacity/fill-opacity/stroke-opacity/fill-rule/linecap/linejoin, currentColor.
Test: `tools/test/www/svg.html`.

**SVG a2 ZROBIONE:** `<path d>` (M L H V C S Q T A Z, krzywe na odcinki), `transform`, `<use>`/`<symbol>`,
CSS `fill`/`stroke`/`stroke-width` (css.c: pola `svg_set`, `fill*`, `stroke*` w `struct style`; CSS wygrywa z atrybutem),
gradient url(#id) = kolor pierwszego `<stop>`, `<img src=.svg>` i `data:image/svg+xml` (`svg_is`/`svg_image`,
`struct image.alpha` -> `gfx_blit_alpha`). `<img>` SVG NIE sprawdzony w QEMU.
**Dalej (pozniej):** prawdziwe gradienty, `<text>`, SVG jako tlo CSS, clipPath/mask, przerysowanie po zmianie SVG przez JS.

**CSS Grid ZROBIONE:** `display:grid` = blok z flaga `st->grid` (css.h), `grid-template-columns` (px, %, fr, auto,
minmax, repeat(N, ...), repeat(auto-fill/auto-fit, ...)), `gap`/`row-gap`/`grid-gap`, `grid-column` (span N, 1 / -1).
`layout_grid` w layout.c; wiersze wyrownane do najwyzszego (drugie przejscie z chwilowa wysokoscia).
Brak: `grid-template-rows`, `grid-template-areas`, `grid-row`, `grid-auto-flow: column`, justify/align-items.
Test: `tools/test/www/grid.html`.

## Programy linuksowe (src/linux.c)

- Statyczne ELF-y x86-64 typu static-PIE (ET_DYN) ładowane pod `USER_BASE + 4 MiB`; ET_EXEC i dynamiczne dają czytelny błąd.
- Wejście przez `syscall` (`syscall_entry` w usermode.S, powrót przez `iretq`), numery i -errno jak w Linuksie; TLS przez `arch_prctl`, FS zapisywany w thread.c.
- Uruchamianie: `busybox ls /` (plik w /programy) albo `linux <plik> argumenty`. Pliki z folderu `linux-bin\` (poza gitem) trafiają do /programy jak moduły.
- Test: `.\tools\test\linux\build.ps1`, w NaszOS `ltest a b`, `ltest crash`, `ltest kernel`. Nieznane wywołania widać w `-debugcon file:debug.txt`.
- Brak: sterowanie zadaniami, biblioteki dynamiczne, sieć, mmap plików.

### Lua (zrobione, część 1 z 2)
- Lua 5.4.9 ze źródeł z lua.org (MIT), budowana gcc w WSL jako static-PIE (glibc): `.\tools\lua\build.ps1` → `linux-bin\lua`. Archiwum `lua-5.4.9.tar.gz` leży w `build\lua\` (poza gitem; po skasowaniu `build` trzeba pobrać ponownie, suma SHA-256 sprawdzana w `build.sh`).
- `lua plik.lua`, samo `lua` = tryb interaktywny (wyjście: Ctrl+D albo `os.exit()`; Ctrl+C przy wpisywaniu też zamyka). Przykłady: `lua /programy/zgadywanka.lua`, `lua /programy/dziennik.lua` (źródła w `tools/lua/przyklady`, testy w `tools/lua/test` – nie trafiają do /programy).
- W linux.c doszło: ioctl TCGETS2/TCSETS2 (nowe glibc; bez tego `isatty` = fałsz), czas procesora dla `os.clock` (`cpu_ticks`, co 10 ms), limit pamięci – program dostaje ENOMEM, gdy zostałoby mniej niż 32 MiB wolnego RAM-u; linia wpisywana do 1023 znaków.
- Sprawdzone w QEMU (tryb tekstowy i Terminal na pulpicie): print, io.read, io.open (r, w, a, r+, seek), io.lines, os.remove, os.time/date, os.clock, math.random, brak pamięci, REPL z Backspace; ltest, pilka, witaj, busybox ls/grep/wc/echo.
- Nie działa: `os.rename` (brak rename) i strzałki w REPL. `io.popen` i `os.execute` działają od części 2b, a Ctrl+C przerywa pętle od części 2c.

### Powłoka `busybox sh` – część 2 podzielona na 2a / 2b / 2c (każda po OK użytkownika)
**2a – procesy (zrobione):**
- `linux_proc.c`: tablica 16 procesów, `fork`/`vfork`/`clone` (zawsze kopia pamięci, bez wątków), `wait4` z zombie i sierotami; program z powłoki NaszOS czeka na wszystko, co po sobie zostawił.
- `execve` w `linux.c` (nieudane zostawia stary program), `/proc/self/exe`, polecenia BusyBoksa widoczne jako `/bin/<nazwa>` (lista `applets`), `PATH=/programy:/bin`.
- Deskryptory wskazują wspólne obiekty `struct file` z licznikiem (wspólna pozycja), `dup/dup2/dup3`, `fcntl` z FD_CLOEXEC; terminal (`struct tty`) wspólny dla rodziny; `poll`/`ppoll`.
- Jedyny sygnał w 2a (pełniejsze w 2c): SIGCHLD dostarczany w `rt_sigsuspend` (potrzebne dla `wait` w powłoce).
- Sprawdzone w QEMU: `busybox sh` (tekst i Terminal na pulpicie): `a && b`, `||`, `for`, `>`, `>>`, `<`, `2>`, `( )`, `&` + `wait`, `ls`, `cat`; 2 x 120 procesów z pętli (`tools/lua/test/petla`) – wolna pamięć bez zmian; zamknięcie okna z działającym `sleep`; ltest (w tym crash i kernel), lua, witaj, pilka.
- Ograniczenia: programów NaszOS (np. `witaj`) nie da się uruchomić z `sh`; skryptów z `#!` i `ps` (/proc) brak; powłoka pisze „job control turned off”.

**2b – potoki (zrobione):**
- Po ludzku: `a | b` działa – wyjście jednego programu płynie do drugiego przez bufor w pamięci systemu.
- Technicznie: `linux_pipe.c` (bufor 64 KiB, najwyżej 64 potoki naraz, zapisy do 4096 B w całości, czekanie na dane/miejsce, koniec danych po zamknięciu ostatniego piszącego, EPIPE), `pipe`/`pipe2` (O_CLOEXEC, O_NONBLOCK), `poll`; SIGPIPE: domyślnie zabija program (w powłoce status 141), zignorowany daje tylko EPIPE.
- Sprawdzone w QEMU bez okna: `ls | grep txt`, `cat plik | wc -l`, `$(...)`, `yes | head`, `seq 100000 | head -n 1`, trzy potoki w ciągu, `<<` (here-doc), potok do `lua`; w Terminalu na pulpicie także zamknięcie okna w trakcie `sleep 100 | cat`. Lua: `io.popen` i `os.execute` teraz działają.
- Pamięć: seria `tools/lua/test/seria` (60 x `$(echo b | cat | wc -c)` i `yes | head`) powtórzona – wolne ramki i przydzielona sterta bez zmian. Seria trwa ok. 22 s (ok. 0,07 s na proces; zadanie czekające w trybie tekstowym usypia procesor do tyknięcia zegara).
- Testy: `tools/lua/test/potoki`, `potoki2`, `seria`, `popen.lua` (jako moduły QEMU, `busybox sh /programy/potoki`).

**2c – Ctrl+C i odporność (zrobione):**
- Po ludzku: Ctrl+C zatrzymuje działający program (także pętlę bez końca), a powłoka i terminal zostają. W linii poleceń `ash` Ctrl+C nic nie robi (tak zachowuje się ten BusyBox) – wpisany tekst kasuje Ctrl+U.
- Technicznie: `linux_signal.c` – sygnały z własną obsługą (ramka na stosie programu z rejestrami i FPU, `rt_sigreturn`, maska `rt_sigprocmask`, SA_RESTART dla read/write/wait4), dostarczane po wywołaniu systemowym, w pętlach czekania i z przerwania zegara. Ctrl+C przy włączonym ISIG wysyła SIGINT wszystkim procesom z jednego uruchomienia; `kill`/`tgkill` (pid -1 i ujemne = ta cała grupa, razem z powłoką, która nią kieruje; przy -1 bez wywołującego).
- Zabezpieczenia: jedno uruchomienie ma najwyżej 12 procesów z 16; po końcu programu z powłoki NaszOS Ctrl+C zabija pozostawione zadania w tle; podrobiona ramka sygnału kończy tylko program.
- Sprawdzone w QEMU bez okna (tryb tekstowy i Terminal na pulpicie): Ctrl+C dla `sleep`, `sleep | cat`, `while :; do :; done`, pętli w Lua, `yes >/dev/null`, `cat`, `trap ... INT`; `kill`, `kill -9`, `trap ... TERM`; bomba `f(){ f|f; }; f` (kończy się komunikatami „can't fork”, system działa); `ltest zle` (złe wskaźniki, limit procesów, własna obsługa sygnału) i `ltest ramka`; dwa przebiegi testów – pamięć bez zmian.
- Testy: `tools/lua/test/kill`, `odpornosc`; `ltest` trzeba przebudować (`.\tools\test\linux\build.ps1`).
- Nie ma: sterowania zadaniami (Ctrl+Z, `fg`, `bg`), SIGCHLD przy końcu dziecka poza `wait`, Ctrl+C dla programów NaszOS (`int 0x80`). Bomba w tle (`f(){ f|f& }; f`) nie była sprawdzana.
