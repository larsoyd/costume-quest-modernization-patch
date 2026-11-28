package main

import (
	"encoding/binary"
	"os"
	"path/filepath"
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

func TestConfigShowsAndChangesSettings(t *testing.T) {
	home := t.TempDir()
	t.Setenv("XDG_DATA_HOME", "")
	dir := filepath.Join(home, ".local/share/doublefine/costumequest")
	os.MkdirAll(dir, 0o755)
	text := "GameOptions{Xres=3440;Yres=1440;Hz=179;VSync=1;Windowed=0;}"
	head := []byte("FPFD\x00\x00\x00\x00\x00\x00\x00\x00")
	binary.LittleEndian.PutUint32(head[8:], uint32(len(text)))
	os.WriteFile(filepath.Join(dir, "options.sav"), append(head, text...), 0o644)
	out, err := run([]string{"config"}, home)
	if err != nil || !strings.Contains(out, "resolution=3440x1440 refresh=179 vsync=true") {
		t.Fatalf("show: %q %v", out, err)
	}
	out, err = run([]string{"config", "--resolution", "2560x1080", "--refresh", "144", "--vsync", "off"}, home)
	if err != nil || !strings.Contains(out, "resolution=2560x1080 refresh=144 vsync=false") {
		t.Fatalf("change: %q %v", out, err)
	}
	out, err = run([]string{"config", "--restore"}, home)
	if err != nil || !strings.Contains(out, "resolution=3440x1440 refresh=179") {
		t.Fatalf("restore: %q %v", out, err)
	}
	if _, err := run([]string{"config", "--vsync", "maybe"}, home); err == nil || !strings.Contains(err.Error(), "refused") {
		t.Fatalf("bad vsync: %v", err)
	}
}
