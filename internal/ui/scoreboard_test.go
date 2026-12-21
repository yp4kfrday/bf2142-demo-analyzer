package ui

import (
	"testing"
	"unicode/utf8"
)

func TestTruncateNickUTF8(t *testing.T) {
	if got := TruncateNick("ShortNick", 22); got != "ShortNick" {
		t.Fatalf("short ASCII modified: %q", got)
	}

	longASCII := "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
	gotASCII := TruncateNick(longASCII, 10)
	if gotASCII != "ABCDEFGHI…" {
		t.Fatalf("ASCII truncate = %q, want %q", gotASCII, "ABCDEFGHI…")
	}

	// Cyrillic multi-byte UTF-8 nickname must truncate by rune count without splitting bytes
	cyrillic := "ДлинныйКириллическийНикнеймИгрока"
	gotCyr := TruncateNick(cyrillic, 12)
	if !utf8.ValidString(gotCyr) {
		t.Fatalf("truncated Cyrillic string is invalid UTF-8: %q", gotCyr)
	}
	if len([]rune(gotCyr)) != 12 {
		t.Fatalf("truncated Cyrillic rune len = %d, want 12 (%q)", len([]rune(gotCyr)), gotCyr)
	}
	if gotCyr != "ДлинныйКири…" {
		t.Fatalf("truncated Cyrillic = %q, want %q", gotCyr, "ДлинныйКири…")
	}

	if got := TruncateNick("Привет", 0); got != "" {
		t.Fatalf("maxRunes=0 got %q, want empty", got)
	}
}
