package engine

import (
	"bufio"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"sort"
	"strconv"
	"strings"

	cqpatch "github.com/larsoyd/costume-quest-modernization-patch"
)

type Change struct {
	Offset, Old, New uint32
	Label            string
}

type Patch struct {
	Game, Folder            string
	OriginalSHA, PatchedSHA string
	EarlierSHA              []string
	Exe, Backup             string
	Release                 bool
	Size                    int
	Changes                 []Change
}

func refused(format string, args ...any) error {
	return fmt.Errorf("refused: "+format, args...)
}

func ParsePatch(manifest, changes string) (Patch, error) {
	var p Patch
	fields := map[string]*string{
		"GAME": &p.Game, "FOLDER": &p.Folder, "ORIGINAL_SHA256": &p.OriginalSHA,
		"PATCHED_SHA256": &p.PatchedSHA, "EXE": &p.Exe, "BACKUP": &p.Backup,
	}
	for _, line := range strings.Split(manifest, "\n") {
		k, v, ok := strings.Cut(strings.TrimRight(line, "\r"), "=")
		if dst := fields[k]; ok && dst != nil {
			*dst = v
		}
		p.Release = p.Release || (ok && k == "RELEASE" && v == "yes")
		if ok && k == "EARLIER_PATCHED_SHA256" {
			p.EarlierSHA = strings.Fields(v)
		}
		if ok && k == "PATCHED_SIZE" {
			n, err := strconv.Atoi(v)
			if err != nil || n <= 0 {
				return p, refused("manifest PATCHED_SIZE %q is not a size", v)
			}
			p.Size = n
		}
	}
	if len(p.OriginalSHA) != 64 || len(p.PatchedSHA) != 64 {
		return p, refused("manifest has no checksums")
	}
	for _, e := range p.EarlierSHA {
		if len(e) != 64 {
			return p, refused("manifest earlier checksum %q is not a sha256", e)
		}
	}
	if p.Exe == "" || p.Backup == "" || p.Folder == "" {
		return p, refused("manifest has no EXE, BACKUP or FOLDER")
	}
	for n, line := range strings.Split(strings.TrimSpace(changes), "\n") {
		f := strings.Split(strings.TrimRight(line, "\r"), "\t")
		if len(f) != 4 {
			return p, refused("change table line %d has %d fields", n+1, len(f))
		}
		var c Change
		for i, dst := range []*uint32{&c.Offset, &c.Old, &c.New} {
			v, err := strconv.ParseUint(f[i], 0, 32)
			if err != nil {
				return p, refused("change table line %d: %v", n+1, err)
			}
			*dst = uint32(v)
		}
		c.Label = f[3]
		p.Changes = append(p.Changes, c)
	}
	return p, nil
}

func Embedded() ([]Patch, error) {
	var ps []Patch
	for _, dir := range cqpatch.PatchDirs {
		m, err := cqpatch.Patches.ReadFile(dir + "/manifest")
		if err != nil {
			return nil, err
		}
		c, err := cqpatch.Patches.ReadFile(dir + "/changes.tsv")
		if err != nil {
			return nil, err
		}
		p, err := ParsePatch(string(m), string(c))
		if err != nil {
			return nil, err
		}
		if p.Release {
			ps = append(ps, p)
		}
	}
	return ps, nil
}

func fileSHA(path string) (string, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", err
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

func (p Patch) apply(data []byte) ([]byte, error) {
	out := append([]byte(nil), data...)
	if p.Size > 0 {
		if p.Size < len(data) {
			return nil, refused("patched size %d is smaller than the original %d", p.Size, len(data))
		}
		out = append(out, make([]byte, p.Size-len(data))...)
	}
	for _, c := range p.Changes {
		if int(c.Offset)+4 > len(out) {
			return nil, refused("offset 0x%08x %s is past the end of the file", c.Offset, c.Label)
		}
		if have := binary.LittleEndian.Uint32(out[c.Offset:]); have != c.Old {
			return nil, refused("offset 0x%08x %s holds 0x%08x, expected 0x%08x", c.Offset, c.Label, have, c.Old)
		}
		binary.LittleEndian.PutUint32(out[c.Offset:], c.New)
	}
	sum := sha256.Sum256(out)
	if got := hex.EncodeToString(sum[:]); got != p.PatchedSHA {
		return nil, refused("patched checksum %s does not match %s", got, p.PatchedSHA)
	}
	return out, nil
}

// a running game holds its executable open, which blocks writing it
func writable(exe string) error {
	f, err := os.OpenFile(exe, os.O_WRONLY, 0)
	if err != nil {
		return refused("cannot write %s, close the game first: %v", exe, err)
	}
	return f.Close()
}

func writeBeside(dest string, data []byte, mode os.FileMode) error {
	tmp, err := os.CreateTemp(filepath.Dir(dest), ".cqmod.")
	if err != nil {
		return err
	}
	defer os.Remove(tmp.Name())
	if _, err := tmp.Write(data); err != nil {
		tmp.Close()
		return err
	}
	if err := tmp.Sync(); err != nil {
		tmp.Close()
		return err
	}
	if err := tmp.Close(); err != nil {
		return err
	}
	if err := os.Chmod(tmp.Name(), mode); err != nil {
		return err
	}
	return os.Rename(tmp.Name(), dest)
}

type target struct {
	Patch
	exe, backup string
	data        []byte
	state       string
}

// load reads each known exe and refuses before any write if one is unknown
func load(ps []Patch, game string) ([]target, error) {
	var ts []target
	for _, p := range ps {
		exe := filepath.Join(game, filepath.FromSlash(p.Exe))
		data, err := os.ReadFile(exe)
		if os.IsNotExist(err) {
			continue
		}
		if err != nil {
			return nil, err
		}
		t := target{Patch: p, exe: exe, backup: filepath.Join(filepath.Dir(exe), p.Backup), data: data}
		sum := sha256.Sum256(data)
		switch got := hex.EncodeToString(sum[:]); got {
		case p.OriginalSHA:
			t.state = "original"
		case p.PatchedSHA:
			t.state = "patched"
		default:
			if slices.Contains(p.EarlierSHA, got) {
				t.state = "outdated"
				break
			}
			return nil, refused("unknown executable %s sha256=%s, expected %s", p.Exe, got, p.OriginalSHA)
		}
		ts = append(ts, t)
	}
	if len(ts) == 0 {
		return nil, refused("game not found: no %s in %s", exeNames(ps), game)
	}
	return ts, nil
}

func exeNames(ps []Patch) string {
	seen := map[string]bool{}
	var n []string
	for _, p := range ps {
		if !seen[p.Exe] {
			seen[p.Exe] = true
			n = append(n, p.Exe)
		}
	}
	return strings.Join(n, " or ")
}

func hasGame(ps []Patch, dir string) bool {
	for _, p := range ps {
		if _, err := os.Stat(filepath.Join(dir, filepath.FromSlash(p.Exe))); err == nil {
			return true
		}
	}
	return false
}

func each(ps []Patch, game string, fn func(target) (string, error)) (string, error) {
	ts, err := load(ps, game)
	if err != nil {
		return "", err
	}
	var msgs []string
	for _, t := range ts {
		msg, err := fn(t)
		if err != nil {
			return "", err
		}
		msgs = append(msgs, t.Exe+"="+msg)
	}
	return strings.Join(msgs, " "), nil
}

func Status(ps []Patch, game string) (string, error) {
	return each(ps, game, func(t target) (string, error) { return t.state, nil })
}

func Install(ps []Patch, game string) (string, error) {
	return each(ps, game, install)
}

func install(t target) (string, error) {
	if t.state == "patched" {
		return "already patched", nil
	}
	if err := writable(t.exe); err != nil {
		return "", err
	}
	st, err := os.Stat(t.exe)
	if err != nil {
		return "", err
	}
	source := t.data
	if t.state == "outdated" {
		if source, err = os.ReadFile(t.backup); err != nil {
			return "", refused("backup %s is missing, use Steam to verify the game files", t.backup)
		}
		if s := sha256.Sum256(source); hex.EncodeToString(s[:]) != t.OriginalSHA {
			return "", refused("backup %s is not the original", t.backup)
		}
	}
	patched, err := t.apply(source)
	if err != nil {
		return "", err
	}
	if _, err := os.Stat(t.backup); err != nil {
		if err := writeBeside(t.backup, t.data, st.Mode().Perm()); err != nil {
			return "", err
		}
	}
	if s, _ := fileSHA(t.backup); s != t.OriginalSHA {
		return "", refused("backup %s is not the original", t.backup)
	}
	if err := writeBeside(t.exe, patched, st.Mode().Perm()); err != nil {
		return "", err
	}
	if t.state == "outdated" {
		return "upgraded to sha256=" + t.PatchedSHA, nil
	}
	return "patched sha256=" + t.PatchedSHA, nil
}

func Uninstall(ps []Patch, game string) (string, error) {
	return each(ps, game, uninstall)
}

func uninstall(t target) (string, error) {
	if t.state == "original" {
		return "not patched, nothing to restore", nil
	}
	if err := writable(t.exe); err != nil {
		return "", err
	}
	data, err := os.ReadFile(t.backup)
	if err != nil {
		return "", refused("backup %s is missing, use Steam to verify the game files", t.backup)
	}
	sum := sha256.Sum256(data)
	if hex.EncodeToString(sum[:]) != t.OriginalSHA {
		return "", refused("backup %s does not match the original", t.backup)
	}
	st, err := os.Stat(t.exe)
	if err != nil {
		return "", err
	}
	if err := writeBeside(t.exe, data, st.Mode().Perm()); err != nil {
		return "", err
	}
	if s, _ := fileSHA(t.exe); s != t.OriginalSHA {
		return "", refused("restore did not verify")
	}
	if err := os.Remove(t.backup); err != nil {
		return "", err
	}
	return "restored sha256=" + t.OriginalSHA, nil
}

var registrySteam = steamFromRegistry

var vdfPath = regexp.MustCompile(`^\s*"path"\s*"(.*)"\s*$`)

func steamRoots(home string) []string {
	var roots []string
	for _, r := range []string{".local/share/Steam", ".steam/steam", ".var/app/com.valvesoftware.Steam/.local/share/Steam"} {
		roots = append(roots, filepath.Join(home, r))
	}
	if r := registrySteam(); r != "" {
		roots = append(roots, filepath.FromSlash(r))
	}
	if pf := os.Getenv("ProgramFiles(x86)"); pf != "" {
		roots = append(roots, filepath.Join(pf, "Steam"))
	}
	return roots
}

func libraries(home string) []string {
	var libs []string
	for _, root := range steamRoots(home) {
		if _, err := os.Stat(filepath.Join(root, "steamapps")); err != nil {
			continue
		}
		libs = append(libs, root)
		f, err := os.Open(filepath.Join(root, "steamapps", "libraryfolders.vdf"))
		if err != nil {
			continue
		}
		sc := bufio.NewScanner(f)
		for sc.Scan() {
			if m := vdfPath.FindStringSubmatch(sc.Text()); m != nil {
				libs = append(libs, strings.ReplaceAll(m[1], `\\`, `\`))
			}
		}
		f.Close()
	}
	return libs
}

// Locate lists every folder in a Steam library that holds one of the patched games
func Locate(ps []Patch, home string) []string {
	folders := map[string]bool{}
	for _, p := range ps {
		folders[p.Folder] = true
	}
	seen := map[string]bool{}
	var found []string
	for _, lib := range libraries(home) {
		for folder := range folders {
			dir := filepath.Join(lib, "steamapps", "common", folder)
			if !hasGame(ps, dir) {
				continue
			}
			if real, err := filepath.EvalSymlinks(dir); err == nil {
				dir = real
			}
			if !seen[dir] {
				seen[dir] = true
				found = append(found, dir)
			}
		}
	}
	sort.Strings(found)
	return found
}

// ResolveGame returns the folders to patch, refusing a game installed twice
func ResolveGame(ps []Patch, home, dir string) ([]string, error) {
	if dir != "" {
		if !hasGame(ps, dir) {
			return nil, refused("game not found: no %s in %s", exeNames(ps), dir)
		}
		abs, err := filepath.Abs(dir)
		return []string{abs}, err
	}
	found := Locate(ps, home)
	if len(found) == 0 {
		return nil, refused("no supported game found in any Steam library, pass --game-dir")
	}
	byFolder := map[string][]string{}
	for _, d := range found {
		byFolder[filepath.Base(d)] = append(byFolder[filepath.Base(d)], d)
	}
	for _, ds := range byFolder {
		if len(ds) > 1 {
			return nil, refused("several installs found (%s), pass --game-dir", strings.Join(ds, ", "))
		}
	}
	return found, nil
}
