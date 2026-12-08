// Package plate validates and normalises Indian licence-plate text read by the OCR.
//
// The OCR confuses look-alike characters (O/0, I/1, S/5, B/8 ...). Because an Indian plate has a fixed
// layout, the confusion can be repaired by position: the state code is letters, the last four
// characters are digits and so on. A read that cannot be made to fit the layout is rejected, so
// garbage text never opens a vehicle session.
package plate

import (
	"strings"
)

// Accepted layouts (after repair):
//
//	standard  SS DD[D] LLL NNNN   state code, 1-2 digit district, 1-3 series letters, 4 digits (MH12AB1234)
//	BH series YY BH NNNN L[L]     bharat series (22BH1234AA)
//
// Older plates without series letters or with fewer than four digits are deliberately not accepted.

// maxRepairs caps how many characters may be changed to make a read fit; more than that is garbage.
const maxRepairs = 2

// oneDigitDistrictStates are the state codes that issue plates with a 1-digit district (DL1CAB1234).
// Offered to every state, the 1-digit layout reads a misread 2-digit district with no repairs
// (UP8OFI7571 for UP80FT7571) and wins over the right layout. Mirrors the edge's
// PLATE_ONE_DIGIT_DISTRICT_STATES default.
var oneDigitDistrictStates = map[string]bool{"DL": true}

// letterToDigit maps a letter the OCR confuses with a digit to that digit; digitToLetter is the reverse
// for the letter positions of a plate.
var letterToDigit = map[byte]byte{
	'O': '0', 'Q': '0', 'D': '0',
	'I': '1', 'L': '1',
	'Z': '2',
	'S': '5',
	'G': '6',
	'B': '8',
}

var digitToLetter = map[byte]byte{
	'0': 'O', '1': 'I', '2': 'Z', '5': 'S', '6': 'G', '8': 'B',
}

// ConfusableFrom and ConfusableTo are the arguments of an SQL translate() (and of Canon) that fold every
// look-alike character onto one representative, so two reads that differ only by a look-alike compare equal.
const (
	ConfusableFrom = "OQDILZSGB"
	ConfusableTo   = "000112568"
)

var stateCodes = map[string]bool{
	"AN": true, "AP": true, "AR": true, "AS": true, "BR": true, "CG": true, "CH": true, "DD": true,
	"DL": true, "DN": true, "GA": true, "GJ": true, "HP": true, "HR": true, "JH": true, "JK": true,
	"KA": true, "KL": true, "LA": true, "LD": true, "MH": true, "ML": true, "MN": true, "MP": true,
	"MZ": true, "NL": true, "OD": true, "OR": true, "PB": true, "PY": true, "RJ": true,
	"SK": true, "TG": true, "TN": true, "TR": true, "TS": true, "UK": true, "UP": true, "WB": true,
}

// Clean upper-cases the text and drops everything that is not a letter or digit.
func Clean(raw string) string {
	var b strings.Builder
	b.Grow(len(raw))
	for i := 0; i < len(raw); i++ {
		c := raw[i]
		switch {
		case c >= 'a' && c <= 'z':
			b.WriteByte(c - 'a' + 'A')
		case (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'):
			b.WriteByte(c)
		}
	}
	return b.String()
}

// Canon folds look-alike characters together. Two plates with the same Canon differ only by OCR look-alikes.
func Canon(s string) string {
	out := []byte(s)
	for i, c := range out {
		if d, ok := letterToDigit[c]; ok {
			out[i] = d
		}
	}
	return string(out)
}

// Normalize returns the repaired plate and true, or "" and false when the text is not an Indian plate.
// Normalize(Normalize(x)) == Normalize(x).
func Normalize(raw string) (string, bool) {
	s := Clean(raw)
	std, stdFix, stdOK := standard(s)
	bh, bhFix, bhOK := bharat(s)
	switch {
	case stdOK && bhOK:
		if bhFix < stdFix {
			return bh, true
		}
		return std, true
	case stdOK:
		return std, true
	case bhOK:
		return bh, true
	}
	return "", false
}

// Valid reports whether the text is an Indian plate (after repair).
func Valid(raw string) bool {
	_, ok := Normalize(raw)
	return ok
}

// asLetters turns s into letters only, repairing digits that look like letters; fixes counts the changes.
func asLetters(s string) (out string, fixes int, ok bool) {
	b := []byte(s)
	for i, c := range b {
		switch {
		case c >= 'A' && c <= 'Z':
		case c >= '0' && c <= '9':
			l, known := digitToLetter[c]
			if !known {
				return "", 0, false
			}
			b[i] = l
			fixes++
		default:
			return "", 0, false
		}
	}
	return string(b), fixes, true
}

// asDigits turns s into digits only, repairing letters that look like digits.
func asDigits(s string) (out string, fixes int, ok bool) {
	b := []byte(s)
	for i, c := range b {
		switch {
		case c >= '0' && c <= '9':
		case c >= 'A' && c <= 'Z':
			d, known := letterToDigit[c]
			if !known {
				return "", 0, false
			}
			b[i] = d
			fixes++
		default:
			return "", 0, false
		}
	}
	return string(b), fixes, true
}

func allZero(s string) bool { return strings.Trim(s, "0") == "" }

// validSeries: RTO series letters never use I or O, so those in a series slot are a misread digit, not a letter.
func validSeries(s string) bool { return !strings.ContainsAny(s, "IO") }

// standard: SS DD[D] LLL NNNN.
func standard(s string) (string, int, bool) {
	n := len(s)
	if n < 8 || n > 11 {
		return "", 0, false
	}
	state, f1, ok := asLetters(s[:2])
	if !ok || !stateCodes[state] {
		return "", 0, false
	}
	number, f2, ok := asDigits(s[n-4:])
	if !ok || allZero(number) {
		return "", 0, false
	}

	body := s[2 : n-4] // district digits then series letters, 2..5 characters
	best, bestFix := "", maxRepairs+1
	for _, districtLen := range []int{2, 1} { // a two-digit district wins a tie
		seriesLen := len(body) - districtLen
		if seriesLen < 1 || seriesLen > 3 {
			continue
		}
		if districtLen == 1 && !oneDigitDistrictStates[state] {
			continue
		}
		district, f3, dok := asDigits(body[:districtLen])
		series, f4, sok := asLetters(body[districtLen:])
		if !dok || !sok || allZero(district) || !validSeries(series) {
			continue
		}
		if fixes := f1 + f2 + f3 + f4; fixes < bestFix {
			best, bestFix = state+district+series+number, fixes
		}
	}
	if best == "" || bestFix > maxRepairs {
		return "", 0, false
	}
	return best, bestFix, true
}

// bharat: YY BH NNNN L[L].
func bharat(s string) (string, int, bool) {
	n := len(s)
	if n < 9 || n > 10 {
		return "", 0, false
	}
	year, f1, ok := asDigits(s[:2])
	if !ok || allZero(year) {
		return "", 0, false
	}
	bh, f2, ok := asLetters(s[2:4])
	if !ok || bh != "BH" {
		return "", 0, false
	}
	number, f3, ok := asDigits(s[4:8])
	if !ok || allZero(number) {
		return "", 0, false
	}
	series, f4, ok := asLetters(s[8:])
	if !ok || !validSeries(series) {
		return "", 0, false
	}
	fixes := f1 + f2 + f3 + f4
	if fixes > maxRepairs {
		return "", 0, false
	}
	return year + bh + number + series, fixes, true
}
