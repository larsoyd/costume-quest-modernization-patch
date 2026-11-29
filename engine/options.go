package engine

import (
	"bytes"
	"encoding/binary"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
)

type Display struct {
	Width, Height, Refresh int
	VSync, Windowed        bool
}

const optionsBackup = ".cqmod-previous"

var resolutionRE = regexp.MustCompile(`^(\d+)x(\d+)$`)

func ParseResolution(s string) (int, int, error) {
	m := resolutionRE.FindStringSubmatch(s)
	if m == nil {
		return 0, 0, refused("resolution %q is not WIDTHxHEIGHT", s)
	}
	w, _ := strconv.Atoi(m[1])
	h, _ := strconv.Atoi(m[2])
	return w, h, nil
}

// the file is FPFD, a zero word, the text length, then the settings text
func readOptions(path string) ([]byte, []byte, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, nil, err
	}
	if len(data) < 12 || !bytes.Equal(data[:4], []byte("FPFD")) {
		return nil, nil, refused("%s is not an options file", path)
	}
	if n := binary.LittleEndian.Uint32(data[8:]); int(n) != len(data)-12 {
		return nil, nil, refused("%s length does not match, header says %d, body has %d", path, n, len(data)-12)
	}
	return data[:12], data[12:], nil
}

func optionRE(key string) *regexp.Regexp {
	return regexp.MustCompile(`([{;])` + key + `=(\d+)(;)`)
}

func intOption(text []byte, key string) (int, error) {
	m := optionRE(key).FindSubmatch(text)
	if m == nil {
		return 0, refused("options file has no %s", key)
	}
	return strconv.Atoi(string(m[2]))
}

func ReadDisplay(path string) (Display, error) {
	_, text, err := readOptions(path)
	if err != nil {
		return Display{}, err
	}
	var d Display
	var vsync, windowed int
	for _, f := range []struct {
		key string
		dst *int
	}{{"Xres", &d.Width}, {"Yres", &d.Height}, {"Hz", &d.Refresh}, {"VSync", &vsync}, {"Windowed", &windowed}} {
		if *f.dst, err = intOption(text, f.key); err != nil {
			return Display{}, err
		}
	}
	d.VSync, d.Windowed = vsync != 0, windowed != 0
	return d, nil
}

func flag01(b bool) int {
	if b {
		return 1
	}
	return 0
}

func WriteDisplay(path string, d Display) error {
	head, text, err := readOptions(path)
	if err != nil {
		return err
	}
	if d.Width < 640 || d.Width > 16384 || d.Height < 480 || d.Height > 8192 || d.Refresh < 1 || d.Refresh > 1000 {
		return refused("display %dx%d at %d Hz is out of range", d.Width, d.Height, d.Refresh)
	}
	values := map[string]int{"Xres": d.Width, "Yres": d.Height, "Hz": d.Refresh, "VSync": flag01(d.VSync), "Windowed": flag01(d.Windowed)}
	for key, v := range values {
		re := optionRE(key)
		if !re.Match(text) {
			return refused("options file has no %s", key)
		}
		text = re.ReplaceAll(text, []byte("${1}"+key+"="+strconv.Itoa(v)+"${3}"))
	}
	out := append(append([]byte(nil), head[:8]...), make([]byte, 4)...)
	binary.LittleEndian.PutUint32(out[8:], uint32(len(text)))
	out = append(out, text...)
	st, err := os.Stat(path)
	if err != nil {
		return err
	}
	if _, err := os.Stat(path + optionsBackup); os.IsNotExist(err) {
		old, err := os.ReadFile(path)
		if err != nil {
			return err
		}
		if err := writeBeside(path+optionsBackup, old, st.Mode().Perm()); err != nil {
			return err
		}
	}
	return writeBeside(path, out, st.Mode().Perm())
}

func RestoreDisplay(path string) error {
	old, err := os.ReadFile(path + optionsBackup)
	if err != nil {
		return refused("no saved settings at %s", path+optionsBackup)
	}
	st, err := os.Stat(path)
	if err != nil {
		return err
	}
	if err := writeBeside(path, old, st.Mode().Perm()); err != nil {
		return err
	}
	return os.Remove(path + optionsBackup)
}

// OptionsPath is where the build in game keeps its settings
func OptionsPath(home, game string) string {
	exe := ""
	for _, e := range []string{"Cq.exe", "Cq.bin.x86"} {
		if _, err := os.Stat(filepath.Join(game, e)); exe == "" && game != "" && err == nil {
			exe = e
		}
	}
	return optionsPath(runtime.GOOS, home, os.Getenv("XDG_DATA_HOME"), os.Getenv("APPDATA"), game, exe)
}

func optionsPath(goos, home, xdg, appdata, game, exe string) string {
	if goos == "windows" || exe == "Cq.exe" {
		if goos != "windows" {
			lib := filepath.Dir(filepath.Dir(filepath.Dir(game)))
			appdata = filepath.Join(lib, "steamapps", "compatdata", "115100", "pfx", "drive_c", "users", "steamuser", "AppData", "Roaming")
		} else if appdata == "" {
			appdata = filepath.Join(home, "AppData", "Roaming")
		}
		return filepath.Join(appdata, "Doublefine", "CostumeQuest", "options.sav")
	}
	if xdg == "" {
		xdg = filepath.Join(home, ".local/share")
	}
	return filepath.Join(xdg, "doublefine/costumequest/options.sav")
}
