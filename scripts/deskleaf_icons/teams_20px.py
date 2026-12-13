#!/usr/bin/env python3
"""Teams at 20 px, drawn by hand after the current logo on the booking page (two people,
no T tile; the SVG rasterizes to a blob): prints kTeams for src/deskleaf/EventIcons.h."""
art = [
".....###............",
"....#####...........",
"....#####...###.....",
"....#####..#####....",
".....###...#####....",
"............###.....",
"....................",
"...#######..........",
"..#########.####....",
"..#########.#####...",
"..#########.#####...",
"..#########.#####...",
"..#########.#####...",
"..#########.#####...",
"..#########.#####...",
"..#########.#####...",
"..#########.####....",
"...########.###.....",
"....#######.........",
"....................",
]
assert all(len(r)==20 for r in art) and len(art)==20
data=[]
for r in art:
    v=int(''.join('1' if c=='#' else '0' for c in r)+'0000',2); data+=[v>>16&255,v>>8&255,v&255]
print('inline constexpr unsigned char kTeams[] = {'+', '.join('0x%02X'%b for b in data)+'};')
