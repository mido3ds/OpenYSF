#pragma once

#include <mu/utils.h>

// Letters made of lines, as the displays of aircraft have them. They stay readable when they are small, turned or seen from
// the side, which a texture of letters doesn't.
//
// Each letter is strokes with spaces between them, and each stroke is points of two digits: x from 0 to 4, and y from 0, the
// base line, to 6, the top.
constexpr float STROKE_FONT_WIDTH   = 4.0f / 6;  // of a letter, in heights of it
constexpr float STROKE_FONT_ADVANCE = 5.5f / 6;  // from a letter to the next one

constexpr mu::StrView STROKE_FONT[64] = {
	"", "2622 2021", "1614 3634", "1115 3135 0242 0444", "453616050413334241301001 2620", "0046 0516150504 3031414030", "4004051625240201102042", "2624", // space to '
	"36242230", "16242210", "0145 0541 2521", "0343 2521", "2110", "0343", "2021", "0046",                             // ( to /
	"103041453616050110", "152620 1030", "05163645440040", "0516364544334241301001 1333", "30360242",                  // 0 to 4
	"460604344341301001", "45361605011030414233 3303", "064610", "13334445361605041302011030414233", "0110304145361605041343", // 5 to 9
	"2122 2425", "2425 2110", "451341", "0444 0242", "053301", "05163645442322 2120",                                  // : to ?
	"413010010516364542222434", "0004264440 0242", "00063645443303 3342413000", "4536160501103041", "00062644422000",  // @ to D
	"46060040 0333", "460600 0333", "45361605011030414323", "0006 4046 0343", "1030 2026 1636", "4641301001",          // E to J
	"0006 4602 1340", "060040", "0006234640", "00064046", "103041453616050110", "00063645443303",                      // K to P
	"103041453616050110 2240", "00063645443303 2340", "453616050413334241301001", "0646 2620", "060110304146",         // Q to U
	"062046", "0610233046", "0046 0640", "062346 2320", "06460040", "36161030", "0640", "16363010", "042644", "0040",  // V to _
};

// strokes of what looks like c: small letters are big ones, and what isn't there is a question mark
constexpr mu::StrView stroke_font_letter(char c) {
	if (c >= 'a' && c <= 'z') {
		c += 'A' - 'a';
	}
	return c >= 32 && c < 32 + 64 ? STROKE_FONT[c - 32] : STROKE_FONT['?' - 32];
}
