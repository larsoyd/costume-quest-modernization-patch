package engine

import (
	"bytes"
	"encoding/binary"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func optionsFile(t *testing.T, text string) string {
	t.Helper()
	body := []byte(text)
	head := make([]byte, 12)
	copy(head, "FPFD")
	binary.LittleEndian.PutUint32(head[8:], uint32(len(body)))
	path := filepath.Join(t.TempDir(), "options.sav")
	if err := os.WriteFile(path, append(head, body...), 0o644); err != nil {
		t.Fatal(err)
	}
	return path
}

const sampleOptions = "GameOptions{RemapA=57;Xres=3440;Brightness=0;Yres=1440;Hz=179;VSync=1;Windowed=0;FXVolume=0.80000001;}"

func TestReadDisplaySettings(t *testing.T) {
	d, err := ReadDisplay(optionsFile(t, sampleOptions))
	if err != nil {
		t.Fatal(err)
	}
	if d != (Display{Width: 3440, Height: 1440, Refresh: 179, VSync: true, Windowed: false}) {
		t.Fatalf("got %+v", d)
	}
}

func TestWriteKeepsOtherSettingsAndLength(t *testing.T) {
	path := optionsFile(t, sampleOptions)
	if err := WriteDisplay(path, Display{Width: 2560, Height: 1080, Refresh: 144, VSync: false}); err != nil {
		t.Fatal(err)
	}
	data, _ := os.ReadFile(path)
	text := string(data[12:])
	want := "GameOptions{RemapA=57;Xres=2560;Brightness=0;Yres=1080;Hz=144;VSync=0;Windowed=0;FXVolume=0.80000001;}"
	if text != want {
		t.Fatalf("text %q", text)
	}
	if n := binary.LittleEndian.Uint32(data[8:]); int(n) != len(text) {
		t.Fatalf("length field %d, body %d", n, len(text))
	}
	if !bytes.Equal(data[:8], []byte("FPFD\x00\x00\x00\x00")) {
		t.Fatalf("header changed %x", data[:8])
	}
}

func TestFirstWriteKeepsBackupAndRestoreBringsItBack(t *testing.T) {
	path := optionsFile(t, sampleOptions)
	original, _ := os.ReadFile(path)
	for _, w := range []int{2560, 1920} {
		if err := WriteDisplay(path, Display{Width: w, Height: 1080, Refresh: 60, VSync: true}); err != nil {
			t.Fatal(err)
		}
	}
	if b, _ := os.ReadFile(path + ".cqmod-previous"); !bytes.Equal(b, original) {
		t.Fatal("backup is not the settings from before the first change")
	}
	if err := RestoreDisplay(path); err != nil {
		t.Fatal(err)
	}
	if b, _ := os.ReadFile(path); !bytes.Equal(b, original) {
		t.Fatal("restore did not bring back the original settings")
	}
	if _, err := os.Stat(path + ".cqmod-previous"); !os.IsNotExist(err) {
		t.Fatal("backup left after restore")
	}
}

func TestUnknownFormatsAreRefused(t *testing.T) {
	cases := map[string][]byte{
		"not an options file":   []byte("hello"),
		"length does not match": append([]byte("FPFD\x00\x00\x00\x00\x05\x00\x00\x00"), []byte(sampleOptions)...),
	}
	for want, data := range cases {
		path := filepath.Join(t.TempDir(), "options.sav")
		os.WriteFile(path, data, 0o644)
		_, err := ReadDisplay(path)
		wantRefused(t, err, want)
		err = WriteDisplay(path, Display{Width: 1920, Height: 1080, Refresh: 60})
		wantRefused(t, err, want)
		if b, _ := os.ReadFile(path); !bytes.Equal(b, data) {
			t.Fatal("refused file was changed")
		}
	}
	_, err := ReadDisplay(optionsFile(t, "GameOptions{Xres=1920;}"))
	wantRefused(t, err, "has no Yres")
}

func TestImpossibleValuesAreRefused(t *testing.T) {
	path := optionsFile(t, sampleOptions)
	for _, d := range []Display{{Width: 0, Height: 1080, Refresh: 60}, {Width: 1920, Height: 1080, Refresh: 0}, {Width: 70000, Height: 1080, Refresh: 60}} {
		wantRefused(t, WriteDisplay(path, d), "out of range")
	}
}

func TestParseDisplayArguments(t *testing.T) {
	w, h, err := ParseResolution("5120x1440")
	if err != nil || w != 5120 || h != 1440 {
		t.Fatalf("%d %d %v", w, h, err)
	}
	if _, _, err := ParseResolution("wide"); err == nil || !strings.Contains(err.Error(), "WIDTHxHEIGHT") {
		t.Fatalf("want refusal, got %v", err)
	}
}

func TestOptionsPathFollowsTheGameBuild(t *testing.T) {
	home := filepath.FromSlash("/h")
	lib := filepath.FromSlash("/games")
	game := filepath.Join(lib, "steamapps", "common", "Costume Quest")
	proton := filepath.Join(lib, "steamapps", "compatdata", "115100", "pfx", "drive_c", "users", "steamuser",
		"AppData", "Roaming", "Doublefine", "CostumeQuest", "options.sav")
	appdata := filepath.FromSlash("/w/AppData/Roaming")
	cases := []struct {
		goos, exe, want string
	}{
		{"linux", "Cq.bin.x86", filepath.Join(home, ".local/share", "doublefine/costumequest/options.sav")},
		{"linux", "Cq.exe", proton},
		{"linux", "", filepath.Join(home, ".local/share", "doublefine/costumequest/options.sav")},
		{"windows", "Cq.exe", filepath.Join(appdata, "Doublefine", "CostumeQuest", "options.sav")},
		{"windows", "", filepath.Join(appdata, "Doublefine", "CostumeQuest", "options.sav")},
	}
	for _, c := range cases {
		if got := optionsPath(c.goos, home, "", appdata, game, c.exe); got != c.want {
			t.Errorf("goos=%s exe=%q: got %s want %s", c.goos, c.exe, got, c.want)
		}
	}
}
