//go:build windows

package main

import (
	"archive/zip"
	"bytes"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestPruneVersionsKeepsNewest(t *testing.T) {
	dir := t.TempDir()
	for _, v := range []string{"0.3.10", "0.3.2", "0.3.9", "0.1.0", "0.2.0"} {
		os.MkdirAll(filepath.Join(dir, "versions", v), 0o755)
	}
	if n := pruneVersions(dir); n != 2 {
		t.Fatalf("удалено %d, ждали 2", n)
	}
	for _, v := range []string{"0.3.10", "0.3.9", "0.3.2"} {
		if !isDir(filepath.Join(dir, "versions", v)) {
			t.Fatalf("удалена свежая %s", v)
		}
	}
}

func TestCmpVer(t *testing.T) {
	if cmpVer("0.3.10", "0.3.9") != 1 || cmpVer("0.4.0", "0.4.0") != 0 || cmpVer("0.2.9", "0.3.0") != -1 {
		t.Fatal("сравнение версий")
	}
}

func TestUnpackBackslashNames(t *testing.T) {
	var buf bytes.Buffer
	zw := zip.NewWriter(&buf)
	for _, n := range []string{`data\`, `data\flutter_assets\`, `data\flutter_assets\a.txt`, `ComboPad.exe`} {
		w, err := zw.Create(n)
		if err != nil {
			t.Fatal(err)
		}
		if !strings.HasSuffix(n, `\`) {
			_, _ = w.Write([]byte("x"))
		}
	}
	_ = zw.Close()
	payload = buf.Bytes()
	dir := filepath.Join(t.TempDir(), "app")
	if err := unpack(dir); err != nil {
		t.Fatal(err)
	}
	for _, f := range []string{"ComboPad.exe", filepath.Join("data", "flutter_assets", "a.txt")} {
		if _, err := os.Stat(filepath.Join(dir, f)); err != nil {
			t.Fatalf("нет %s: %v", f, err)
		}
	}
}

func writeApp(t *testing.T, dir, version string) {
	t.Helper()
	app := filepath.Join(dir, "app")
	if err := os.MkdirAll(app, 0o755); err != nil {
		t.Fatal(err)
	}
	os.WriteFile(filepath.Join(app, "version.txt"), []byte(version), 0o644)
	os.WriteFile(filepath.Join(app, "ComboPad.exe"), []byte("exe "+version), 0o644)
}

// Обновление: новая версия на месте, прежняя — в versions\ для отката, мусора нет.
func TestSwapAppKeepsPreviousVersion(t *testing.T) {
	dir := t.TempDir()
	writeApp(t, dir, "0.0.1")
	newDir := filepath.Join(dir, "app.new")
	os.MkdirAll(newDir, 0o755)
	os.WriteFile(filepath.Join(newDir, "version.txt"), []byte(Version), 0o644)
	kept, err := swapApp(dir, filepath.Join(dir, "app"), newDir, func(string, ...any) {})
	if err != nil || kept != "0.0.1" {
		t.Fatalf("kept=%q err=%v", kept, err)
	}
	if v := installedVersion(dir); v != Version {
		t.Fatalf("установлена %q", v)
	}
	if !isFile(filepath.Join(dir, "versions", "0.0.1", "ComboPad.exe")) {
		t.Fatal("прежняя версия не сохранена")
	}
	ents, _ := os.ReadDir(dir)
	for _, e := range ents {
		if e.Name() != "app" && e.Name() != "versions" {
			t.Fatalf("остался мусор: %s", e.Name())
		}
	}
}

// Файл прежней версии занят: установка останавливается, ничего не удалив и не сломав.
func TestSwapAppLockedLeavesOldIntact(t *testing.T) {
	dir := t.TempDir()
	writeApp(t, dir, "0.0.1")
	locked, err := os.Open(filepath.Join(dir, "app", "ComboPad.exe")) // без FILE_SHARE_DELETE
	if err != nil {
		t.Fatal(err)
	}
	defer locked.Close()
	newDir := filepath.Join(dir, "app.new")
	os.MkdirAll(newDir, 0o755)
	_, err = swapApp(dir, filepath.Join(dir, "app"), newDir, func(string, ...any) {})
	if err == nil {
		t.Fatal("ожидалась ошибка: папка занята")
	}
	if b, _ := os.ReadFile(filepath.Join(dir, "app", "ComboPad.exe")); string(b) != "exe 0.0.1" {
		t.Fatalf("прежняя версия повреждена: %q", b)
	}
	if isDir(newDir) {
		t.Fatal("распакованная новая версия не убрана")
	}
}

// Ярлыки — через COM, без PowerShell: создаются в «Пуске» и на рабочем столе (в песочнице),
// ведут на программу; снятая галочка удаляет только свой ярлык.
func TestShortcutsWithoutPowerShell(t *testing.T) {
	sb := t.TempDir()
	t.Setenv("COMBOPAD_SETUP_SANDBOX", sb)
	dir := t.TempDir()
	writeApp(t, dir, "0.0.1")
	if err := applyShortcuts(dir, choices{Desktop: true, StartMenu: true}); err != nil {
		t.Fatal(err)
	}
	desk, progs := linkFolders()
	for _, lnk := range []string{filepath.Join(desk, "ComboPad.lnk"), filepath.Join(progs, "ComboPad.lnk")} {
		if !isFile(lnk) {
			t.Fatalf("нет ярлыка %s", lnk)
		}
		if got := shortcutTarget(lnk); !samePath(got, appExe(dir)) {
			t.Fatalf("ярлык ведёт на %q, а не на %q", got, appExe(dir))
		}
	}
	// чужой ярлык с тем же именем не трогаем
	other := t.TempDir()
	writeApp(t, other, "0.0.1")
	if err := createShortcut(filepath.Join(desk, "ComboPad.lnk"), appExe(other), other, "", ""); err != nil {
		t.Fatal(err)
	}
	if err := applyShortcuts(dir, choices{}); err != nil {
		t.Fatal(err)
	}
	if isFile(filepath.Join(progs, "ComboPad.lnk")) {
		t.Fatal("свой ярлык не удалён")
	}
	if !isFile(filepath.Join(desk, "ComboPad.lnk")) {
		t.Fatal("удалён чужой ярлык")
	}
}
