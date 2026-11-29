package engine

import (
	"bytes"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

type fakeExe struct {
	original, patched []byte
	patch             Patch
}

func shaHex(b []byte) string {
	s := sha256.Sum256(b)
	return hex.EncodeToString(s[:])
}

func newExe(t *testing.T, folder, exe, backup string) fakeExe {
	t.Helper()
	fe := fakeExe{original: make([]byte, 4096)}
	if _, err := rand.Read(fe.original); err != nil {
		t.Fatal(err)
	}
	binary.LittleEndian.PutUint32(fe.original[0x100:], 0x8b53448b)
	binary.LittleEndian.PutUint32(fe.original[0x200:], 0x00000a00)
	fe.patched = append([]byte(nil), fe.original...)
	binary.LittleEndian.PutUint32(fe.patched[0x100:], 0x45122fe8)
	binary.LittleEndian.PutUint32(fe.patched[0x200:], 0x90909090)
	manifest := fmt.Sprintf("GAME=test\nFOLDER=%s\nORIGINAL_SHA256=%s\nPATCHED_SHA256=%s\nEXE=%s\nBACKUP=%s\nCHANGES=changes.tsv\n",
		folder, shaHex(fe.original), shaHex(fe.patched), exe, backup)
	changes := "0x00000100\t0x8b53448b\t0x45122fe8\tviewport\n0x00000200\t0x00000a00\t0x90909090\tcave\n"
	p, err := ParsePatch(manifest, changes)
	if err != nil {
		t.Fatal(err)
	}
	fe.patch = p
	return fe
}

type fixture struct {
	home, game string
	cq1, cq2   fakeExe
}

func newFixture(t *testing.T) *fixture {
	t.Helper()
	dir := t.TempDir()
	f := &fixture{home: filepath.Join(dir, "home")}
	f.game = filepath.Join(f.home, ".local/share/Steam/steamapps/common/Costume Quest")
	f.cq1 = newExe(t, "Costume Quest", "Cq.bin.x86", "Cq.bin.x86.cqmod-original")
	f.cq2 = newExe(t, "CostumeQuest2", "Linux/Bin/Cq2", "Cq2.cqmod-original")
	f.write(t, f.game, "Cq.bin.x86", f.cq1.original, 0o751)
	return f
}

func (f *fixture) patches() []Patch { return []Patch{f.cq1.patch, f.cq2.patch} }

func (f *fixture) write(t *testing.T, dir, rel string, data []byte, mode os.FileMode) {
	t.Helper()
	p := filepath.Join(dir, filepath.FromSlash(rel))
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(p, data, mode); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(p, mode); err != nil {
		t.Fatal(err)
	}
}

func read(t *testing.T, path string) []byte {
	t.Helper()
	b, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return b
}

func (f *fixture) exe() string    { return filepath.Join(f.game, "Cq.bin.x86") }
func (f *fixture) backup() string { return filepath.Join(f.game, "Cq.bin.x86.cqmod-original") }

func leftovers(t *testing.T, dir string) []string {
	t.Helper()
	m, _ := filepath.Glob(filepath.Join(dir, ".cqmod.*"))
	return m
}

func wantRefused(t *testing.T, err error, part string) {
	t.Helper()
	if err == nil || !strings.Contains(err.Error(), "refused") || !strings.Contains(err.Error(), part) {
		t.Fatalf("want refusal containing %q, got %v", part, err)
	}
}

func TestInstallPatchesAndKeepsOriginalBackup(t *testing.T) {
	f := newFixture(t)
	msg, err := Install(f.patches(), f.game)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.patched) {
		t.Fatalf("executable is not the patched build, msg=%q", msg)
	}
	if !bytes.Equal(read(t, f.backup()), f.cq1.original) {
		t.Fatal("backup is not the original")
	}
	if st, _ := os.Stat(f.exe()); runtime.GOOS != "windows" && st.Mode().Perm() != 0o751 {
		t.Fatalf("mode %o, want 751", st.Mode().Perm())
	}
	if l := leftovers(t, f.game); len(l) != 0 {
		t.Fatalf("temp files left: %v", l)
	}
}

func TestInstallTwiceIsNoop(t *testing.T) {
	f := newFixture(t)
	if _, err := Install(f.patches(), f.game); err != nil {
		t.Fatal(err)
	}
	msg, err := Install(f.patches(), f.game)
	if err != nil || !strings.Contains(msg, "already patched") {
		t.Fatalf("second install: %q %v", msg, err)
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.patched) || !bytes.Equal(read(t, f.backup()), f.cq1.original) {
		t.Fatal("second install changed files")
	}
}

func TestUnknownExecutableIsRefusedUntouched(t *testing.T) {
	f := newFixture(t)
	other := append([]byte(nil), f.cq1.original...)
	other[7] ^= 1
	f.write(t, f.game, "Cq.bin.x86", other, 0o755)
	_, err := Install(f.patches(), f.game)
	wantRefused(t, err, "unknown executable")
	if !bytes.Equal(read(t, f.exe()), other) {
		t.Fatal("unknown executable was modified")
	}
	if _, err := os.Stat(f.backup()); !os.IsNotExist(err) {
		t.Fatal("backup written for an unknown executable")
	}
}

func TestChangeTableThatDoesNotMatchIsRefused(t *testing.T) {
	f := newFixture(t)
	p := f.cq1.patch
	p.Changes = append([]Change(nil), p.Changes...)
	p.Changes[1].Old = 0x12345678
	_, err := Install([]Patch{p}, f.game)
	wantRefused(t, err, "holds 0x00000a00, expected 0x12345678")
	if !bytes.Equal(read(t, f.exe()), f.cq1.original) {
		t.Fatal("executable modified after a mismatch")
	}
}

func TestForeignBackupIsRefused(t *testing.T) {
	f := newFixture(t)
	f.write(t, f.game, "Cq.bin.x86.cqmod-original", []byte("not the game"), 0o644)
	_, err := Install(f.patches(), f.game)
	wantRefused(t, err, "is not the original")
	if !bytes.Equal(read(t, f.exe()), f.cq1.original) {
		t.Fatal("executable modified with a foreign backup")
	}
}

func TestUninstallRestoresOriginalBytes(t *testing.T) {
	f := newFixture(t)
	if _, err := Install(f.patches(), f.game); err != nil {
		t.Fatal(err)
	}
	if _, err := Uninstall(f.patches(), f.game); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.original) {
		t.Fatal("restore is not byte for byte")
	}
	if _, err := os.Stat(f.backup()); !os.IsNotExist(err) {
		t.Fatal("backup left after restore")
	}
	msg, err := Uninstall(f.patches(), f.game)
	if err != nil || !strings.Contains(msg, "nothing to restore") {
		t.Fatalf("second uninstall: %q %v", msg, err)
	}
}

func TestUninstallWithoutBackupIsRefused(t *testing.T) {
	f := newFixture(t)
	f.write(t, f.game, "Cq.bin.x86", f.cq1.patched, 0o755)
	_, err := Uninstall(f.patches(), f.game)
	wantRefused(t, err, "missing")
	if !bytes.Equal(read(t, f.exe()), f.cq1.patched) {
		t.Fatal("executable changed without a backup")
	}
}

func TestUninstallWithDamagedBackupIsRefused(t *testing.T) {
	f := newFixture(t)
	if _, err := Install(f.patches(), f.game); err != nil {
		t.Fatal(err)
	}
	f.write(t, f.game, "Cq.bin.x86.cqmod-original", []byte("damaged"), 0o644)
	_, err := Uninstall(f.patches(), f.game)
	wantRefused(t, err, "does not match the original")
	if !bytes.Equal(read(t, f.exe()), f.cq1.patched) {
		t.Fatal("executable replaced by a damaged backup")
	}
}

// an older release build sits in place of the exe, listed in the manifest
func (f *fixture) earlier(t *testing.T) []byte {
	t.Helper()
	old := append([]byte(nil), f.cq1.patched...)
	binary.LittleEndian.PutUint32(old[0x400:], 0xc3909090)
	f.cq1.patch.EarlierSHA = []string{strings.Repeat("0", 64), shaHex(old)}
	f.write(t, f.game, "Cq.bin.x86", old, 0o751)
	return old
}

func TestEarlierBuildIsUpgradedFromBackup(t *testing.T) {
	f := newFixture(t)
	f.earlier(t)
	f.write(t, f.game, "Cq.bin.x86.cqmod-original", f.cq1.original, 0o644)
	if st, err := Status(f.patches(), f.game); err != nil || !strings.Contains(st, "outdated") {
		t.Fatalf("status %q %v, want outdated", st, err)
	}
	msg, err := Install(f.patches(), f.game)
	if err != nil || !strings.Contains(msg, "upgraded") {
		t.Fatalf("install %q %v", msg, err)
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.patched) {
		t.Fatal("executable is not the current build")
	}
	if !bytes.Equal(read(t, f.backup()), f.cq1.original) {
		t.Fatal("backup changed")
	}
	if st, _ := os.Stat(f.exe()); runtime.GOOS != "windows" && st.Mode().Perm() != 0o751 {
		t.Fatalf("mode %o, want 751", st.Mode().Perm())
	}
}

func TestEarlierBuildIsRestored(t *testing.T) {
	f := newFixture(t)
	f.earlier(t)
	f.write(t, f.game, "Cq.bin.x86.cqmod-original", f.cq1.original, 0o644)
	if _, err := Uninstall(f.patches(), f.game); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.original) {
		t.Fatal("restore is not byte for byte")
	}
}

func TestEarlierBuildWithoutGoodBackupIsRefused(t *testing.T) {
	for _, backup := range [][]byte{nil, []byte("damaged")} {
		f := newFixture(t)
		old := f.earlier(t)
		if backup != nil {
			f.write(t, f.game, "Cq.bin.x86.cqmod-original", backup, 0o644)
		}
		_, err := Install(f.patches(), f.game)
		wantRefused(t, err, "backup")
		if !bytes.Equal(read(t, f.exe()), old) {
			t.Fatal("earlier build changed without a good backup")
		}
	}
}

func TestEarlierChecksumsAreParsed(t *testing.T) {
	m := fmt.Sprintf("FOLDER=x\nORIGINAL_SHA256=%s\nPATCHED_SHA256=%s\nEXE=x\nBACKUP=y\nEARLIER_PATCHED_SHA256=%s %s\n",
		strings.Repeat("a", 64), strings.Repeat("b", 64), strings.Repeat("c", 64), strings.Repeat("d", 64))
	p, err := ParsePatch(m, "0x0\t0x0\t0x0\tx\n")
	if err != nil || len(p.EarlierSHA) != 2 || p.EarlierSHA[1] != strings.Repeat("d", 64) {
		t.Fatalf("earlier %v %v", p.EarlierSHA, err)
	}
	if _, err := ParsePatch(m+"EARLIER_PATCHED_SHA256=short\n", "0x0\t0x0\t0x0\tx\n"); err == nil {
		t.Fatal("short earlier checksum accepted")
	}
}

func TestReadOnlyFolderFailsWithoutDamage(t *testing.T) {
	if runtime.GOOS == "windows" || os.Geteuid() == 0 {
		t.Skip("permission bits do not stop this user")
	}
	f := newFixture(t)
	if err := os.Chmod(f.game, 0o555); err != nil {
		t.Fatal(err)
	}
	defer os.Chmod(f.game, 0o755)
	if _, err := Install(f.patches(), f.game); err == nil {
		t.Fatal("install succeeded in a read-only folder")
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.original) {
		t.Fatal("executable damaged")
	}
}

func TestSubfolderExecutable(t *testing.T) {
	f := newFixture(t)
	cq2 := filepath.Join(f.home, ".local/share/Steam/steamapps/common/CostumeQuest2")
	f.write(t, cq2, "Linux/Bin/Cq2", f.cq2.original, 0o755)
	if _, err := Install(f.patches(), cq2); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(read(t, filepath.Join(cq2, "Linux/Bin/Cq2")), f.cq2.patched) {
		t.Fatal("subfolder executable not patched")
	}
	if !bytes.Equal(read(t, filepath.Join(cq2, "Linux/Bin/Cq2.cqmod-original")), f.cq2.original) {
		t.Fatal("backup not beside the subfolder executable")
	}
}

func TestLocateFindsBothGamesAcrossLibraries(t *testing.T) {
	f := newFixture(t)
	lib := filepath.Join(f.home, "games")
	cq2 := filepath.Join(lib, "steamapps/common/CostumeQuest2")
	f.write(t, cq2, "Linux/Bin/Cq2", f.cq2.original, 0o755)
	vdf := fmt.Sprintf("\"libraryfolders\"\n{\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"%s\"\n\t}\n}\n", lib)
	f.write(t, filepath.Join(f.home, ".local/share/Steam"), "steamapps/libraryfolders.vdf", []byte(vdf), 0o644)
	dirs, err := ResolveGame(f.patches(), f.home, "")
	if err != nil {
		t.Fatal(err)
	}
	if len(dirs) != 2 || filepath.Base(dirs[0]) != "Costume Quest" || filepath.Base(dirs[1]) != "CostumeQuest2" {
		t.Fatalf("found %v", dirs)
	}
}

func TestSameGameInstalledTwiceIsRefused(t *testing.T) {
	f := newFixture(t)
	lib := filepath.Join(f.home, "games")
	f.write(t, filepath.Join(lib, "steamapps/common/Costume Quest"), "Cq.bin.x86", f.cq1.original, 0o755)
	vdf := fmt.Sprintf("\"path\"\t\t\"%s\"\n", lib)
	f.write(t, filepath.Join(f.home, ".local/share/Steam"), "steamapps/libraryfolders.vdf", []byte(vdf), 0o644)
	_, err := ResolveGame(f.patches(), f.home, "")
	wantRefused(t, err, "several installs found")
}

func TestNoGameIsRefused(t *testing.T) {
	_, err := ResolveGame(newFixture(t).patches(), t.TempDir(), "")
	wantRefused(t, err, "no supported game found")
	_, err = ResolveGame(newFixture(t).patches(), t.TempDir(), t.TempDir())
	wantRefused(t, err, "game not found")
}

func TestParsePatchRejectsBrokenTables(t *testing.T) {
	good := "FOLDER=x\nORIGINAL_SHA256=" + strings.Repeat("a", 64) + "\nPATCHED_SHA256=" + strings.Repeat("b", 64) + "\nEXE=e\nBACKUP=b\n"
	cases := map[string][2]string{
		"no checksums":     {"FOLDER=x\nEXE=e\nBACKUP=b\n", ""},
		"has no EXE":       {strings.Replace(good, "EXE=e\n", "", 1), ""},
		"has 3 fields":     {good, "0x1\t0x2\t0x3\n"},
		"invalid syntax":   {good, "0x1\tzz\t0x3\tlabel\n"},
		"has no EXE, BACK": {strings.Replace(good, "FOLDER=x\n", "", 1), ""},
	}
	for want, c := range cases {
		_, err := ParsePatch(c[0], c[1])
		wantRefused(t, err, want)
	}
}

func TestEmbeddedPatchesParse(t *testing.T) {
	ps, err := Embedded()
	if err != nil {
		t.Fatal(err)
	}
	var exes []string
	for _, p := range ps {
		if len(p.Changes) == 0 || p.Folder != "Costume Quest" {
			t.Fatalf("unreleased or empty patch ships: %s", p.Game)
		}
		exes = append(exes, p.Exe)
	}
	if strings.Join(exes, ",") != "Cq.bin.x86,Cq.exe" {
		t.Fatalf("only the released Linux and Windows builds may ship, got %v", exes)
	}
}

func TestLocateFindsFlatpakSteam(t *testing.T) {
	f := newFixture(t)
	flat := filepath.Join(f.home, ".var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/CostumeQuest2")
	f.write(t, flat, "Linux/Bin/Cq2", f.cq2.original, 0o755)
	found := Locate(f.patches(), f.home)
	if len(found) != 2 || filepath.Base(found[1]) != "CostumeQuest2" {
		t.Fatalf("found %v", found)
	}
}

func grownExe(t *testing.T) fakeExe {
	t.Helper()
	fe := newExe(t, "Costume Quest", "Cq.exe", "Cq.exe.cqmod-original")
	fe.patched = append(fe.patched, make([]byte, 0x200)...)
	binary.LittleEndian.PutUint32(fe.patched[4096:], 0xc3c3c3c3)
	binary.LittleEndian.PutUint32(fe.patched[4096+0x1fc:], 0x0badf00d)
	manifest := fmt.Sprintf("FOLDER=Costume Quest\nORIGINAL_SHA256=%s\nPATCHED_SHA256=%s\nPATCHED_SIZE=%d\nEXE=Cq.exe\nBACKUP=Cq.exe.cqmod-original\n",
		shaHex(fe.original), shaHex(fe.patched), len(fe.patched))
	changes := "0x00000100\t0x8b53448b\t0x45122fe8\tviewport\n0x00000200\t0x00000a00\t0x90909090\tcave\n" +
		"0x00001000\t0x00000000\t0xc3c3c3c3\tcqmod\n0x000011fc\t0x00000000\t0x0badf00d\tcqmod\n"
	p, err := ParsePatch(manifest, changes)
	if err != nil {
		t.Fatal(err)
	}
	fe.patch = p
	return fe
}

func TestInstallGrowsAndUninstallShrinks(t *testing.T) {
	f := newFixture(t)
	g := grownExe(t)
	f.write(t, f.game, "Cq.exe", g.original, 0o644)
	exe := filepath.Join(f.game, "Cq.exe")
	if _, err := Install([]Patch{g.patch}, f.game); err != nil {
		t.Fatal(err)
	}
	if got := read(t, exe); !bytes.Equal(got, g.patched) {
		t.Fatalf("installed %d bytes, want the %d byte patched build", len(got), len(g.patched))
	}
	if _, err := Uninstall([]Patch{g.patch}, f.game); err != nil {
		t.Fatal(err)
	}
	if got := read(t, exe); !bytes.Equal(got, g.original) {
		t.Fatalf("restored %d bytes, want the %d byte original", len(got), len(g.original))
	}
}

func TestGrowthRefusals(t *testing.T) {
	g := grownExe(t)
	past := g.patch
	past.Changes = append(append([]Change(nil), past.Changes...), Change{Offset: uint32(past.Size), Label: "cqmod"})
	_, err := past.apply(g.original)
	wantRefused(t, err, "past the end")
	small := g.patch
	small.Size = len(g.original) - 4
	_, err = small.apply(g.original)
	wantRefused(t, err, "smaller than the original")
	none := g.patch
	none.Size = 0
	_, err = none.apply(g.original)
	wantRefused(t, err, "past the end")
	for _, bad := range []string{"PATCHED_SIZE=12k\n", "PATCHED_SIZE=0\n", "PATCHED_SIZE=-4\n"} {
		m := "FOLDER=x\nORIGINAL_SHA256=" + strings.Repeat("a", 64) + "\nPATCHED_SHA256=" + strings.Repeat("b", 64) + "\nEXE=e\nBACKUP=b\n" + bad
		_, err := ParsePatch(m, "")
		wantRefused(t, err, "PATCHED_SIZE")
	}
}

func TestRegistrySteamRootIsSearched(t *testing.T) {
	f := newFixture(t)
	tmp, err := filepath.EvalSymlinks(t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	steam := filepath.Join(tmp, "Steam")
	game := filepath.Join(steam, "steamapps", "common", "Costume Quest")
	f.write(t, game, "Cq.bin.x86", f.cq1.original, 0o755)
	os.Remove(f.exe())
	defer func(old func() string) { registrySteam = old }(registrySteam)
	registrySteam = func() string { return filepath.ToSlash(steam) }
	dirs, err := ResolveGame(f.patches(), f.home, "")
	if err != nil || len(dirs) != 1 || dirs[0] != game {
		t.Fatalf("found %v %v, want %s", dirs, err, game)
	}
}

func TestExecutableInUseIsRefusedUntouched(t *testing.T) {
	if runtime.GOOS != "windows" && os.Geteuid() == 0 {
		t.Skip("permission bits do not stop this user")
	}
	f := newFixture(t)
	if err := os.Chmod(f.exe(), 0o444); err != nil {
		t.Fatal(err)
	}
	defer os.Chmod(f.exe(), 0o755)
	_, err := Install(f.patches(), f.game)
	wantRefused(t, err, "close the game")
	if _, err := os.Stat(f.backup()); err == nil {
		t.Fatal("backup written for an executable in use")
	}
	if !bytes.Equal(read(t, f.exe()), f.cq1.original) {
		t.Fatal("executable changed")
	}
}

func TestRestoreOfExecutableInUseIsRefused(t *testing.T) {
	if runtime.GOOS != "windows" && os.Geteuid() == 0 {
		t.Skip("permission bits do not stop this user")
	}
	f := newFixture(t)
	if _, err := Install(f.patches(), f.game); err != nil {
		t.Fatal(err)
	}
	if err := os.Chmod(f.exe(), 0o444); err != nil {
		t.Fatal(err)
	}
	defer os.Chmod(f.exe(), 0o755)
	_, err := Uninstall(f.patches(), f.game)
	wantRefused(t, err, "close the game")
	if !bytes.Equal(read(t, f.exe()), f.cq1.patched) || !bytes.Equal(read(t, f.backup()), f.cq1.original) {
		t.Fatal("files changed")
	}
}
