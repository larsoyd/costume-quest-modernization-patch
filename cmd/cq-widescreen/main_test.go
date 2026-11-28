package main

import (
	"strings"
	"testing"
)

func TestUnknownCommandIsRefused(t *testing.T) {
	for _, args := range [][]string{nil, {"patch"}, {"install", "--bogus"}} {
		if _, err := run(args, t.TempDir()); err == nil || !strings.Contains(err.Error(), "refused") {
			t.Fatalf("args %v: want refusal, got %v", args, err)
		}
	}
}

func TestInstallWithoutGameIsRefused(t *testing.T) {
	_, err := run([]string{"install"}, t.TempDir())
	if err == nil || !strings.Contains(err.Error(), "no supported game found") {
		t.Fatalf("want not found refusal, got %v", err)
	}
}

func TestLocateWithoutSteamIsEmpty(t *testing.T) {
	out, err := run([]string{"locate"}, t.TempDir())
	if err != nil || out != "" {
		t.Fatalf("locate: %q %v", out, err)
	}
}
