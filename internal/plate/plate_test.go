package plate

import (
	"strings"
	"testing"
)

func TestNormalizeAcceptsRealPlates(t *testing.T) {
	cases := map[string]string{
		"AP39TA1234":     "AP39TA1234",
		"ap 39 ta 1234":  "AP39TA1234",
		"AP-39-TA-1234":  "AP39TA1234",
		"MH12AB1234":     "MH12AB1234",
		"DL1CAB1234":     "DL1CAB1234", // one-digit district, three series letters
		"KA01A1234":      "KA01A1234",
		"TG09AB1234":     "TG09AB1234", // Telangana's new code
		"TS09AB1234":     "TS09AB1234",
		"22BH1234AA":     "22BH1234AA",
		"21BH0001A":      "21BH0001A",
		"  AP39TA1234  ": "AP39TA1234",
	}
	for in, want := range cases {
		got, ok := Normalize(in)
		if !ok || got != want {
			t.Errorf("Normalize(%q) = %q, %v; want %q", in, got, ok, want)
		}
	}
}

// Measured on the gate clips: with the 1-digit district offered to every state, the lorry TN52Q8058
// read TN5ZQ8058 became TN-5-ZQ-8058 with no repairs and beat TN52Q8058, which needs one, in every
// run. Only Delhi issues 1-digit districts.
func TestOneDigitDistrictsOnlyForTheStatesThatIssueThem(t *testing.T) {
	cases := map[string]string{
		"TN5ZQ8058":  "TN52Q8058",
		"KA5ZAB1234": "KA52AB1234",
		"UP8OFT7571": "UP80FT7571",
		"DL1CAB1234": "DL1CAB1234",
		"DLICAB1234": "DL1CAB1234",
	}
	for in, want := range cases {
		got, ok := Normalize(in)
		if !ok || got != want {
			t.Errorf("Normalize(%q) = %q, %v; want %q", in, got, ok, want)
		}
	}
	if got, ok := Normalize("HR1A1234"); ok {
		t.Errorf("Normalize(HR1A1234) = %q; Haryana has no 1-digit districts", got)
	}
}

func TestNormalizeRepairsLookAlikesByPosition(t *testing.T) {
	cases := map[string]string{
		"AP39TAI234":  "AP39TA1234", // I in the number
		"AP39TA12S4":  "AP39TA1254", // S in the number
		"AP39TAl234":  "AP39TA1234", // lower-case l
		"APO9TA1234":  "AP09TA1234", // O in the district
		"AP39T41234":  "",           // 4 is not a look-alike of a letter
		"AP39TI1234":  "",           // I never appears in an RTO series
		"AP39T01234":  "",           // nor does O
		"AP39TA1B34":  "AP39TA1834", // B in the number
		"MH12A81234":  "MH12AB1234", // 8 in the series letters
		"4P39TA1234":  "",           // not a repairable state code
		"A939TA1234":  "",           // 9 is not a look-alike of P
		"MH12AB123O":  "MH12AB1230", // O at the end
		"2OBH1234AA":  "20BH1234AA",
		"22BH12340AA": "",
	}
	for in, want := range cases {
		got, ok := Normalize(in)
		if want == "" {
			if ok {
				t.Errorf("Normalize(%q) = %q, want rejected", in, got)
			}
			continue
		}
		if !ok || got != want {
			t.Errorf("Normalize(%q) = %q, %v; want %q", in, got, ok, want)
		}
	}
}

func TestNormalizeRejectsGarbage(t *testing.T) {
	for _, in := range []string{
		"", "P2439", "1234", "ABCD", "AB", "XX39TA1234", // unknown state
		"AP39TA123", // number too short
		"AP39TA12345",
		"AP00TA1234", // district 00
		"AP39TA0000", // number 0000
		"AP391234",   // no series letters
		"AP39TAAA1234AB",
		"HELLOWORLD",
		"TRUCK",
		"00000000",
		"AP39TA1ZZZ", // too many repairs
		"00BH1234AA",
	} {
		if got, ok := Normalize(in); ok {
			t.Errorf("Normalize(%q) = %q, want rejected", in, got)
		}
	}
}

func TestNormalizeIsIdempotent(t *testing.T) {
	for _, in := range []string{
		"AP39TA1234", "AP3STAI234", "DL1CAB1234", "MH1ZAB1234", "22BH1234AA", "TGO9AB1234", "KA01A1234", "MH12A81234",
	} {
		first, ok := Normalize(in)
		if !ok {
			t.Errorf("Normalize(%q) rejected", in)
			continue
		}
		second, ok2 := Normalize(first)
		if !ok2 || second != first {
			t.Errorf("Normalize not idempotent: %q -> %q -> %q (%v)", in, first, second, ok2)
		}
	}
}

// Sequential fleet plates are different trucks and must never fold together.
func TestCanonKeepsSequentialFleetPlatesApart(t *testing.T) {
	a, _ := Normalize("AP39TA1234")
	b, _ := Normalize("AP39TA1235")
	c, _ := Normalize("AP39TA1243")
	if Canon(a) == Canon(b) || Canon(a) == Canon(c) || Canon(b) == Canon(c) {
		t.Fatalf("sequential plates folded together: %s %s %s", Canon(a), Canon(b), Canon(c))
	}
}

func TestCanonFoldsLookAlikes(t *testing.T) {
	if Canon("AP39TA1B34") != Canon("AP39TA1834") {
		t.Error("B and 8 should fold together")
	}
	if Canon("MH12AO1234") != Canon("MH12A01234") {
		t.Error("O and 0 should fold together")
	}
}

// The SQL translate() arguments and Canon must describe the same folding.
func TestConfusableConstantsMatchCanon(t *testing.T) {
	if len(ConfusableFrom) != len(ConfusableTo) {
		t.Fatalf("translate arguments differ in length: %q %q", ConfusableFrom, ConfusableTo)
	}
	for i := 0; i < len(ConfusableFrom); i++ {
		in := string(ConfusableFrom[i])
		if got := Canon(in); got != string(ConfusableTo[i]) {
			t.Errorf("Canon(%q) = %q, translate says %q", in, got, string(ConfusableTo[i]))
		}
	}
	if strings.ContainsAny(Canon("0123456789"), "OQDILZSGB") {
		t.Error("Canon leaves a look-alike letter behind")
	}
}
