//go:build windows

package main

// Установка ComboPad (как у Nora): своё окно, «Обзор…», ярлыки, автозапуск,
// «Установить» / «Обновить» / «Переустановить», запись в «Установленные приложения».
//
// Папка установки (по умолчанию %LOCALAPPDATA%\Programs\ComboPad, без прав администратора):
//   app\            текущая версия (ComboPad.exe и её файлы), app\version.txt
//   versions\<v>\   прежние версии — для отката (хранятся три последние)
//   combopad-setup.exe  копия установщика — для удаления и отката
//   combopad.ico, logs\install.log
// Настройки и привязка iPad — отдельно (HKCU\Software\ComboPad, %LOCALAPPDATA%\ComboPad); установка их не трогает.

import (
	_ "embed"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"syscall"
	"time"
	"unsafe"
)

//go:embed combopad.ico
var appICO []byte

//go:embed icon.png
var appPNG []byte

const uninstallKeyBase = `Software\Microsoft\Windows\CurrentVersion\Uninstall\ComboPad`

// ---------- язык окна и шагов ----------

var lang = ""

var enText = map[string]string{
	"Установка ComboPad":                       "ComboPad setup",
	"Не указана папка установки":               "Install folder is not set",
	"Нет доступа к папке %s — выберите другую": "No access to %s — choose another folder",
	"Папка: ": "Folder: ",
	"Закрываю запущенную ComboPad":      "Closing the running ComboPad",
	"Запущенная ComboPad закрыта":       "The running ComboPad was closed",
	"ComboPad не была запущена":         "ComboPad was not running",
	"Обновить ComboPad не удалось:\n\n": "Could not update ComboPad:\n\n",
	"Распаковываю программу":            "Unpacking the program",
	"Программа на месте":                "Program is in place",
	"Файлы прежней версии заняты другой программой (%v). Закройте её (или подождите, пока антивирус закончит проверку) и запустите установку снова — ничего не изменено": "Files of the previous version are in use by another program (%v). Close it (or wait for the antivirus scan to finish) and run the installer again — nothing was changed",
	"Прежняя версия %s сохранена для отката": "Previous version %s kept for rollback",
	"Создаю ярлыки":                          "Creating shortcuts",
	"Ярлыки: рабочий стол и «Пуск»":          "Shortcuts: desktop and Start menu",
	"Ярлык на рабочем столе":                 "Desktop shortcut",
	"Ярлык в меню «Пуск»":                    "Start menu shortcut",
	"Без ярлыков":                            "No shortcuts",
	"Ярлыки не созданы":                      "Shortcuts were not created",
	"Запуск вместе с Windows":                "Start with Windows",
	"Без автозапуска":                        "No autostart",
	"Автозапуск не настроен":                 "Autostart was not set",
	"Добавляю в «Установленные приложения»":  "Adding to “Installed apps”",
	"Добавлено в «Установленные приложения»": "Added to “Installed apps”",
	"Не добавлено в «Приложения»":            "Not added to “Installed apps”",
	"Убираю лишнее":                          "Cleaning up",
	"Лишнего нет":                            "Nothing to clean",
	"Удалено старых файлов: %d":              "Old files removed: %d",
	"Куда установить ComboPad":               "Where to install ComboPad",
	"Удалить ComboPad?\n\nБудут удалены программа, ярлыки, автозапуск и запись в «Установленных приложениях».": "Uninstall ComboPad?\n\nThe program, shortcuts, autostart and the “Installed apps” entry will be removed.",
	"Удалить ещё настройки и привязку iPad?\n\n%s\n\nНет — останутся на случай повторной установки.":           "Also delete settings and the iPad pairing?\n\n%s\n\nNo — they stay in case you reinstall.",
	"ComboPad удалена.":                                      "ComboPad has been uninstalled.",
	"Удаление ComboPad":                                      "Uninstall ComboPad",
	"Не удалось установить ComboPad:\n\n":                    "Could not install ComboPad:\n\n",
	"Установить ComboPad %s в папку\n%s ?":                   "Install ComboPad %s to\n%s ?",
	"ComboPad — iPad и Apple Pencil как графический планшет": "ComboPad — iPad and Apple Pencil as a drawing tablet",
}

func T(s string) string {
	if lang == "en" {
		if v, ok := enText[s]; ok {
			return v
		}
	}
	return s
}

func Tf(s string, a ...any) string { return fmt.Sprintf(T(s), a...) }

// ---------- где что лежит ----------

func sandbox() string { return os.Getenv("COMBOPAD_SETUP_SANDBOX") }

func uninstallKey() string {
	if sandbox() != "" {
		return uninstallKeyBase + "Sandbox"
	}
	return uninstallKeyBase
}

func defaultDir() string {
	if loc := installLocation(); loc != "" && isFile(filepath.Join(loc, "app", "ComboPad.exe")) {
		return loc
	}
	if sb := sandbox(); sb != "" {
		return filepath.Join(sb, "Programs", "ComboPad")
	}
	return filepath.Join(os.Getenv("LOCALAPPDATA"), "Programs", "ComboPad")
}

func appExe(dir string) string { return filepath.Join(dir, "app", "ComboPad.exe") }

func installedVersion(dir string) string {
	b, err := os.ReadFile(filepath.Join(dir, "app", "version.txt"))
	if err != nil {
		if isFile(appExe(dir)) {
			return "?"
		}
		return ""
	}
	return strings.TrimSpace(string(b))
}

// cmpVer сравнивает версии вида 0.3.2: -1, 0, 1.
func cmpVer(a, b string) int {
	pa, pb := strings.Split(a, "."), strings.Split(b, ".")
	for i := 0; i < len(pa) || i < len(pb); i++ {
		var x, y int
		if i < len(pa) {
			fmt.Sscan(pa[i], &x)
		}
		if i < len(pb) {
			fmt.Sscan(pb[i], &y)
		}
		if x != y {
			if x < y {
				return -1
			}
			return 1
		}
	}
	return 0
}

var (
	pSHGetKnownFolderPath = shell32.NewProc("SHGetKnownFolderPath")
	folderDesktop         = syscall.GUID{Data1: 0xB4BFCC3A, Data2: 0xDB2C, Data3: 0x424C, Data4: [8]byte{0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41}}
	folderPrograms        = syscall.GUID{Data1: 0xA77F5D77, Data2: 0x2E2B, Data3: 0x44C3, Data4: [8]byte{0xA6, 0xA2, 0xAB, 0xA6, 0x01, 0x05, 0x4A, 0x51}}
)

func knownFolder(id *syscall.GUID) string {
	var p *uint16
	r, _, _ := pSHGetKnownFolderPath.Call(uintptr(unsafe.Pointer(id)), 0, 0, uintptr(unsafe.Pointer(&p)))
	if p != nil {
		defer pCoTaskMemFree.Call(uintptr(unsafe.Pointer(p)))
	}
	if r != 0 || p == nil {
		return ""
	}
	return utf16PtrToString(p)
}

// linkFolders — рабочий стол и «Пуск → Программы» (в песочнице — внутри неё).
func linkFolders() (desktop, programs string) {
	if sb := sandbox(); sb != "" {
		return filepath.Join(sb, "Desktop"), filepath.Join(sb, "StartMenu")
	}
	return knownFolder(&folderDesktop), knownFolder(&folderPrograms)
}

// ---------- галочки ----------

type choices struct {
	Desktop   bool   `json:"desktop"`
	StartMenu bool   `json:"startMenu"`
	Autostart bool   `json:"autostart"`
	Launch    bool   `json:"launch"`
	Lang      string `json:"lang"`
}

// defaultChoices: новая установка — оба ярлыка и автозапуск (перо готово сразу после входа в Windows);
// обновление — как сейчас.
func defaultChoices(dir string) choices {
	if installedVersion(dir) == "" {
		return choices{Desktop: true, StartMenu: true, Autostart: true, Launch: true}
	}
	desk, progs := linkFolders()
	return choices{
		Desktop:   desk != "" && isFile(filepath.Join(desk, "ComboPad.lnk")),
		StartMenu: progs != "" && isFile(filepath.Join(progs, "ComboPad.lnk")),
		Autostart: autostartOn(dir),
		Launch:    true,
	}
}

func autostartOn(dir string) bool {
	if sb := sandbox(); sb != "" {
		return isFile(filepath.Join(sb, "autostart.txt"))
	}
	v, _, err := regGet(runKey, "ComboPad")
	return err == nil && strings.Contains(strings.ToLower(v), strings.ToLower(appExe(dir)))
}

// Язык окна установщика при обновлении: ComboPad пока только на русском, язык не запоминается.
// Настройки ComboPad (её язык, монитор, тема) — HKCU\Software\ComboPad.
const settingsKey = `Software\ComboPad`

// previousLang — язык, выбранный в ComboPad («ru» / «en»); "" — «как в Windows» или ComboPad ещё не было.
func previousLang(string) string {
	if sandbox() != "" {
		return ""
	}
	if v, _, err := regGet(settingsKey, "Language"); err == nil && (v == "ru" || v == "en") {
		return v
	}
	return ""
}

// applyLanguage — язык, выбранный в окне установщика, становится языком ComboPad.
// Если ComboPad и так будет на этом языке (её настройка или «как в Windows»), ничего не меняем.
// true — настройка записана.
func applyLanguage(l string) bool {
	if (l != "ru" && l != "en") || sandbox() != "" {
		return false
	}
	prev := previousLang("")
	if prev == l || (prev == "" && systemLanguage() == l) {
		return false
	}
	if err := regCreate(settingsKey); err != nil {
		return false
	}
	return regSet(settingsKey, "Language", l) == nil
}

func applyAutostart(dir string, c choices) error {
	if sb := sandbox(); sb != "" {
		f := filepath.Join(sb, "autostart.txt")
		if c.Autostart {
			os.MkdirAll(sb, 0o755)
			return os.WriteFile(f, []byte(appExe(dir)), 0o644)
		}
		os.Remove(f)
		return nil
	}
	if c.Autostart {
		// --minimized: при входе в Windows ComboPad сразу в трее (как и галочка в её настройках)
		return regSet(runKey, "ComboPad", fmt.Sprintf(`"%s" --minimized`, appExe(dir)))
	}
	if autostartOn(dir) {
		regDelete(runKey, "ComboPad")
	}
	return nil
}

// sandboxApps — запись «Установленных приложений» в песочнице: файл, а не реестр.
func sandboxApps() string { return filepath.Join(sandbox(), "installed-app.txt") }

// installLocation — куда ComboPad уже установлена ("" — не установлена).
func installLocation() string {
	if sandbox() != "" {
		b, _ := os.ReadFile(sandboxApps())
		return strings.TrimSpace(string(b))
	}
	loc, _, err := regGet(uninstallKey(), "InstallLocation")
	if err != nil {
		return ""
	}
	return loc
}

// forgetUninstall — убрать запись «Установленных приложений».
func forgetUninstall() {
	if sandbox() != "" {
		_ = os.Remove(sandboxApps())
		return
	}
	regDeleteTree(uninstallKey())
}

func registerUninstall(dir string) error {
	if sb := sandbox(); sb != "" {
		// песочница систему не трогает: запись — файлом внутри неё
		_ = os.MkdirAll(sb, 0o755)
		return os.WriteFile(sandboxApps(), []byte(dir), 0o644)
	}
	k := uninstallKey()
	if err := regCreate(k); err != nil {
		return err
	}
	setup := filepath.Join(dir, "combopad-setup.exe")
	var size uint32
	filepath.Walk(filepath.Join(dir, "app"), func(_ string, fi os.FileInfo, err error) error {
		if err == nil && !fi.IsDir() {
			size += uint32(fi.Size() / 1024)
		}
		return nil
	})
	for name, v := range map[string]string{
		"DisplayName":          "ComboPad",
		"DisplayVersion":       Version,
		"Publisher":            "ComboPad",
		"InstallLocation":      dir,
		"DisplayIcon":          filepath.Join(dir, "combopad.ico"),
		"UninstallString":      fmt.Sprintf(`"%s" --uninstall`, setup),
		"QuietUninstallString": fmt.Sprintf(`"%s" --uninstall --yes`, setup),
		"InstallDate":          time.Now().Format("20060102"),
	} {
		if err := regSet(k, name, v); err != nil {
			return err
		}
	}
	for name, v := range map[string]uint32{"NoModify": 1, "NoRepair": 1, "EstimatedSize": size} {
		if err := regSetDWORD(k, name, v); err != nil {
			return err
		}
	}
	return nil
}

// ---------- установка ----------

type result struct {
	dir      string
	warnings []string
	err      error
}

func copyFile(src, dst string) error {
	b, err := os.ReadFile(src)
	if err != nil {
		return err
	}
	return os.WriteFile(dst, b, 0o755)
}

// pruneVersions — оставить три последние прежние версии.
func pruneVersions(dir string) int {
	root := filepath.Join(dir, "versions")
	ents, err := os.ReadDir(root)
	if err != nil {
		return 0
	}
	var vs []string
	for _, e := range ents {
		if e.IsDir() {
			vs = append(vs, e.Name())
		}
	}
	sort.Slice(vs, func(i, j int) bool { return cmpVer(vs[i], vs[j]) > 0 })
	n := 0
	for i, v := range vs {
		if i >= keepVersions {
			if os.RemoveAll(filepath.Join(root, v)) == nil {
				n++
			}
		}
	}
	return n
}

func doInstall(self, dir string, c choices, step func(id, state, text string)) (res result) {
	if step == nil {
		step = func(string, string, string) {}
	}
	var logf *os.File
	logLine := func(format string, a ...any) {
		if logf != nil {
			fmt.Fprintf(logf, "%s  %s\r\n", time.Now().Format("2006-01-02 15:04:05"), fmt.Sprintf(format, a...))
		}
	}
	defer func() {
		if res.err != nil {
			logLine("ОШИБКА: %v", res.err)
		} else {
			logLine("Готово")
		}
		if logf != nil {
			logf.Close()
		}
	}()

	step("dir", "run", T("Папка: ")+dir)
	dir = strings.TrimSpace(dir)
	if dir == "" {
		res.err = errors.New(T("Не указана папка установки"))
		step("dir", "err", res.err.Error())
		return
	}
	dir, _ = filepath.Abs(dir)
	if err := os.MkdirAll(filepath.Join(dir, "logs"), 0o755); err != nil {
		res.err = errors.New(Tf("Нет доступа к папке %s — выберите другую", dir))
		step("dir", "err", res.err.Error())
		return
	}
	dir = longPath(dir)
	res.dir = dir
	logf, _ = os.OpenFile(filepath.Join(dir, "logs", "install.log"), os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o644)
	logLine("Установка ComboPad %s из %s в %s", Version, self, dir)
	step("dir", "ok", T("Папка: ")+dir)

	step("stop", "run", T("Закрываю запущенную ComboPad"))
	if stopApp(appExe(dir)) {
		logLine("Запущенная ComboPad закрыта")
		step("stop", "ok", T("Запущенная ComboPad закрыта"))
	} else {
		step("stop", "ok", T("ComboPad не была запущена"))
	}

	step("copy", "run", T("Распаковываю программу"))
	newDir := filepath.Join(dir, "app.new")
	if err := unpack(newDir); err != nil {
		res.err = err
		step("copy", "err", err.Error())
		return
	}
	_ = os.WriteFile(filepath.Join(newDir, "version.txt"), []byte(Version), 0o644)
	cur := filepath.Join(dir, "app")
	kept, err := swapApp(dir, cur, newDir, logLine)
	if err != nil {
		res.err = err
		step("copy", "err", err.Error())
		return
	}
	if !samePath(self, filepath.Join(dir, "combopad-setup.exe")) {
		_ = copyFile(self, filepath.Join(dir, "combopad-setup.exe"))
	}
	_ = os.WriteFile(filepath.Join(dir, "combopad.ico"), appICO, 0o644)
	logLine("Программа распакована в %s; прежняя версия: %q", cur, kept)
	if kept != "" {
		step("copy", "ok", Tf("Прежняя версия %s сохранена для отката", kept))
	} else {
		step("copy", "ok", T("Программа на месте"))
	}

	step("links", "run", T("Создаю ярлыки"))
	if err := applyShortcuts(dir, c); err != nil {
		logLine("Ярлыки: %v", err)
		res.warnings = append(res.warnings, T("Ярлыки не созданы"))
		step("links", "warn", T("Ярлыки не созданы"))
	} else {
		switch {
		case c.Desktop && c.StartMenu:
			step("links", "ok", T("Ярлыки: рабочий стол и «Пуск»"))
		case c.Desktop:
			step("links", "ok", T("Ярлык на рабочем столе"))
		case c.StartMenu:
			step("links", "ok", T("Ярлык в меню «Пуск»"))
		default:
			step("links", "ok", T("Без ярлыков"))
		}
	}

	if applyLanguage(c.Lang) {
		logLine("Язык ComboPad: %s", c.Lang)
	}
	step("sys", "run", T("Запуск вместе с Windows"))
	if err := applyAutostart(dir, c); err != nil {
		logLine("Автозапуск: %v", err)
		res.warnings = append(res.warnings, T("Автозапуск не настроен"))
		step("sys", "warn", T("Автозапуск не настроен"))
	} else if c.Autostart {
		step("sys", "ok", T("Запуск вместе с Windows"))
	} else {
		step("sys", "ok", T("Без автозапуска"))
	}

	step("reg", "run", T("Добавляю в «Установленные приложения»"))
	if err := registerUninstall(dir); err != nil {
		logLine("Приложения: %v", err)
		res.warnings = append(res.warnings, T("Не добавлено в «Приложения»"))
		step("reg", "warn", T("Не добавлено в «Приложения»"))
	} else {
		step("reg", "ok", T("Добавлено в «Установленные приложения»"))
	}

	step("clean", "run", T("Убираю лишнее"))
	n := pruneVersions(dir)
	if n > 0 {
		step("clean", "ok", Tf("Удалено старых файлов: %d", n))
	} else {
		step("clean", "ok", T("Лишнего нет"))
	}
	return
}

// swapApp ставит новую программу (newDir) на место прежней (cur) только переименованиями.
// Прежняя папка отодвигается целиком: если её файлы заняты (антивирус, открытый файл),
// установка останавливается, ничего не удалив, — а не удаляет папку по частям.
// Возвращает версию, сохранённую в versions\ для отката ("" — не сохранялась).
func swapApp(dir, cur, newDir string, logLine func(string, ...any)) (string, error) {
	if !isDir(cur) {
		return "", os.Rename(newDir, cur)
	}
	old := installedVersion(dir)
	if old == "" || old == "?" {
		old = "old-" + time.Now().Format("20060102-150405")
	}
	aside := filepath.Join(dir, "app.old-"+time.Now().Format("20060102-150405"))
	var err error
	for i := 0; i < 8; i++ {
		if err = os.Rename(cur, aside); err == nil {
			break
		}
		time.Sleep(250 * time.Millisecond)
	}
	if err != nil {
		_ = os.RemoveAll(newDir)
		return "", errors.New(Tf("Файлы прежней версии заняты другой программой (%v). Закройте её (или подождите, пока антивирус закончит проверку) и запустите установку снова — ничего не изменено", err))
	}
	if err := os.Rename(newDir, cur); err != nil {
		_ = os.Rename(aside, cur) // вернуть как было
		return "", err
	}
	kept := ""
	if old != Version {
		dst := filepath.Join(dir, "versions", old)
		_ = os.MkdirAll(filepath.Join(dir, "versions"), 0o755)
		_ = os.RemoveAll(dst)
		if err := os.Rename(aside, dst); err == nil {
			kept = old
		} else {
			logLine("Прежняя версия %s не сохранена для отката: %v", old, err)
		}
	}
	cleanupAside(dir)
	return kept, nil
}

// cleanupAside убирает отодвинутые папки app.old-* (переустановка той же версии и остатки
// прошлых попыток). Занятые сейчас — останутся до следующей установки.
func cleanupAside(dir string) {
	ents, _ := os.ReadDir(dir)
	for _, e := range ents {
		if e.IsDir() && strings.HasPrefix(e.Name(), "app.old-") {
			_ = os.RemoveAll(filepath.Join(dir, e.Name()))
		}
	}
}

// launchApp запускает установленную ComboPad; args — те же параметры, что были у неё до
// обновления (профиль, папка данных), готовой строкой командной строки.
func launchApp(dir string, args string) {
	exe := appExe(dir)
	cmd := exec.Command(exe)
	cmd.Dir = filepath.Join(dir, "app")
	if strings.TrimSpace(args) != "" {
		cmd.SysProcAttr = &syscall.SysProcAttr{CmdLine: `"` + exe + `" ` + args}
	}
	_ = startDetached(cmd)
}

// leaveWorkingDir уводит установщик из рабочей папки, доставшейся от запустившей его
// программы (ComboPad запускает обновление из своей папки app — её и надо переименовать).
func leaveWorkingDir() {
	_ = os.Chdir(os.TempDir())
}

// ---------- окно ----------

func jsJSON(v any) string {
	b, _ := json.Marshal(v)
	return string(b)
}

// suggestDir — выбрали «общую» папку (D:\Programs) — ставим в подпапку ComboPad.
func suggestDir(p string) string {
	if isFile(appExe(p)) || strings.EqualFold(filepath.Base(p), "ComboPad") {
		return p
	}
	if ents, err := os.ReadDir(p); err == nil && len(ents) == 0 {
		return p
	}
	return filepath.Join(p, "ComboPad")
}

func webviewDataDir() string { return filepath.Join(os.TempDir(), "ComboPad-Setup-WebView2") }

func dirInfo(p string) map[string]any {
	v := installedVersion(p)
	mode := "install"
	switch {
	case v == "":
	case v == Version:
		mode = "reinstall"
	case v == "?" || cmpVer(v, Version) < 0:
		mode = "update"
	default:
		mode = "downgrade"
	}
	return map[string]any{"dir": p, "mode": mode, "installed": v, "opts": defaultChoices(p)}
}

func installWithUI(self string, dir string) (code int, shown bool) {
	var (
		mu         sync.Mutex
		installing bool
		launch     bool
		doneDir    string
	)
	code = 1
	d := &htmlDialog{}
	d.canClose = func() bool { mu.Lock(); defer mu.Unlock(); return !installing }
	sendDir := func(p string) { d.eval("setDir(" + jsJSON(dirInfo(p)) + ")") }
	d.onMsg = func(d *htmlDialog, raw string) {
		var m struct {
			Cmd string `json:"cmd"`
			Dir string `json:"dir"`
			choices
		}
		if json.Unmarshal([]byte(raw), &m) != nil {
			return
		}
		switch m.Cmd {
		case "ready":
			d.eval("init(" + jsJSON(map[string]any{"version": Version, "lang": lang}) + ")")
			sendDir(dir)
		case "lang":
			lang = m.Lang
			pSetWindowTextW.Call(d.hwnd, uintptr(unsafe.Pointer(u16(T("Установка ComboPad")))))
		case "check":
			sendDir(strings.TrimSpace(m.Dir))
		case "browse":
			if p, ok := pickFolder(d.hwnd, T("Куда установить ComboPad"), m.Dir); ok {
				sendDir(suggestDir(p))
			}
		case "install":
			mu.Lock()
			if installing {
				mu.Unlock()
				return
			}
			installing = true
			mu.Unlock()
			lang = m.Lang
			go func() {
				res := doInstall(self, m.Dir, m.choices, func(id, state, text string) {
					d.eval("step(" + jsJSON(id) + "," + jsJSON(state) + "," + jsJSON(text) + ")")
				})
				mu.Lock()
				installing = false
				mu.Unlock()
				if res.err != nil {
					code = 2
					d.eval("fail(" + jsJSON(res.err.Error()) + ")")
					return
				}
				code, doneDir, launch = 0, res.dir, m.Launch
				d.eval("done(" + jsJSON(map[string]any{"dir": res.dir, "warnings": res.warnings, "launch": m.Launch}) + ")")
				if m.Launch && len(res.warnings) == 0 {
					time.AfterFunc(1200*time.Millisecond, d.close)
				}
			}()
		case "close":
			d.close()
		}
	}
	html := strings.Replace(setupHTML, "{{LOGO}}", "data:image/png;base64,"+base64.StdEncoding.EncodeToString(appPNG), 1)
	if !runHTMLDialog(T("Установка ComboPad"), 560, 600, html, d) {
		return 0, false
	}
	if code == 0 && launch && doneDir != "" {
		launchApp(doneDir, "")
	}
	return code, true
}

// installWithMessageBoxes — если WebView2 нет: простой вопрос и установка с галочками по умолчанию.
func installWithMessageBoxes(self, dir string) int {
	if msgBox(Tf("Установить ComboPad %s в папку\n%s ?", Version, dir), T("Установка ComboPad"), 0x4|0x20) != 6 {
		return 1
	}
	c := defaultChoices(dir)
	c.Lang = lang
	res := doInstall(self, dir, c, nil)
	if res.err != nil {
		msgBox(T("Не удалось установить ComboPad:\n\n")+res.err.Error(), "ComboPad", 0x10)
		return 2
	}
	launchApp(res.dir, "")
	return 0
}

func uninstallMain(yes bool) int {
	self, _ := os.Executable()
	dir := filepath.Dir(longPath(self))
	if !yes && msgBox(T("Удалить ComboPad?\n\nБудут удалены программа, ярлыки, автозапуск и запись в «Установленных приложениях»."), T("Удаление ComboPad"), 0x4|0x20) != 6 {
		return 1
	}
	stopApp(appExe(dir))
	_ = applyShortcuts(dir, choices{})
	_ = applyAutostart(dir, choices{})
	forgetUninstall()
	for _, p := range []string{"app", "app.new", "versions", "logs", "combopad.ico"} {
		os.RemoveAll(filepath.Join(dir, p))
	}
	data := filepath.Join(os.Getenv("LOCALAPPDATA"), "ComboPad")
	if !yes && sandbox() == "" &&
		msgBox(Tf("Удалить ещё настройки и привязку iPad?\n\n%s\n\nНет — останутся на случай повторной установки.", data), T("Удаление ComboPad"), 0x4|0x20|0x100) == 6 {
		os.RemoveAll(data)
		regDeleteTree(`Software\ComboPad`)
	}
	if !yes {
		msgBox(T("ComboPad удалена."), "ComboPad", 0x40)
	}
	// Свой exe и папку из себя не удалить: это сделает cmd через пару секунд после выхода
	// (так же убирают за собой установщики Discord и Slack). Папка — только если пуста.
	del := exec.Command("cmd.exe")
	hideConsole(del)
	del.SysProcAttr.CmdLine = fmt.Sprintf(`cmd.exe /d /c "ping -n 3 127.0.0.1 >nul & del /f /q "%s" & rd "%s""`, self, dir)
	_ = startDetached(del)
	return 0
}

const setupHTML = `<!doctype html><html lang="ru" translate="no"><head><meta charset="utf-8">
<meta name="color-scheme" content="light dark"><meta name="viewport" content="width=device-width, initial-scale=1">
<style>
:root { --bg:#f3f5fa; --card:#fff; --text:#0f172a; --muted:#5b6478; --line:#e1e6f0; --accent:#0891b2; --accent-ink:#fff; --ok:#16a34a; --err:#dc2626; --warn:#d97706; }
@media (prefers-color-scheme: dark) { :root { --bg:#0a0f1e; --card:#111a31; --text:#e6ebf5; --muted:#95a0bd; --line:#1d2945; --accent:#22d3ee; --accent-ink:#04212b; --ok:#4ade80; --err:#f87171; --warn:#fbbf24; } }
* { box-sizing: border-box; }
html, body { margin: 0; height: 100%; background: var(--bg); color: var(--text); font: 14px/1.5 "Segoe UI Variable Text", "Segoe UI", system-ui, sans-serif; user-select: none; }
body { display: flex; flex-direction: column; padding: 26px 30px 22px; }
.head { display: flex; gap: 16px; align-items: center; margin-bottom: 22px; position: relative; }
.head img { width: 60px; height: 60px; filter: drop-shadow(0 4px 10px rgba(8, 145, 178, .3)); }
.langsw { position: absolute; top: -8px; right: -8px; display: flex; gap: 2px; padding: 2px; border: 1px solid var(--line); border-radius: 8px; background: var(--card); }
.langsw button { padding: 3px 10px; font-size: 12px; border: 0; border-radius: 6px; background: transparent; color: var(--muted); }
.langsw button.on { background: var(--accent); color: var(--accent-ink); }
h1 { margin: 0; font-size: 22px; } .sub { color: var(--muted); }
.head > div:last-child { flex: 1; min-width: 0; }
label.f { display: block; font-weight: 600; margin-bottom: 6px; }
.row { display: flex; gap: 8px; }
input[type=text] { flex: 1; font: inherit; padding: 8px 10px; border: 1px solid var(--line); border-radius: 8px; background: var(--card); color: var(--text); user-select: text; }
input[type=text]:focus { outline: 2px solid color-mix(in srgb, var(--accent) 45%, transparent); border-color: var(--accent); }
button { font: inherit; font-weight: 600; padding: 8px 16px; border-radius: 8px; border: 1px solid var(--line); background: var(--card); color: var(--text); cursor: pointer; }
button.primary { background: var(--accent); border-color: var(--accent); color: var(--accent-ink); }
button:disabled { opacity: .5; cursor: default; }
.hint { color: var(--muted); font-size: 12.5px; margin: 6px 0 16px; }
.chk { display: flex; gap: 9px; align-items: center; margin: 7px 0; cursor: pointer; }
.grp { font-weight: 600; margin: 4px 0 0; }
.pair { display: flex; gap: 28px; margin-bottom: 10px; }
.chk input { width: 17px; height: 17px; accent-color: var(--accent); }
.foot { margin-top: auto; display: flex; justify-content: flex-end; gap: 10px; padding-top: 18px; }
.badge { display: inline-block; font-size: 12px; font-weight: 600; padding: 1px 8px; border-radius: 99px; background: color-mix(in srgb, var(--accent) 16%, transparent); color: var(--accent); margin-left: 6px; }
#steps { list-style: none; padding: 0; margin: 0; }
#steps li { display: flex; gap: 10px; align-items: center; padding: 6px 0; color: var(--muted); }
#steps li.run, #steps li.ok, #steps li.warn, #steps li.err { color: var(--text); }
.mark { width: 20px; height: 20px; flex: none; display: grid; place-items: center; }
.mark svg { width: 18px; height: 18px; }
li.ok .mark { color: var(--ok); } li.warn .mark { color: var(--warn); } li.err .mark { color: var(--err); }
.spin { width: 15px; height: 15px; border: 2px solid var(--line); border-top-color: var(--accent); border-radius: 50%; animation: s .8s linear infinite; }
@keyframes s { to { transform: rotate(360deg); } }
.dot { width: 7px; height: 7px; border-radius: 50%; background: var(--line); }
.msg { margin-top: 14px; padding: 10px 12px; border-radius: 8px; background: var(--card); border: 1px solid var(--line); }
.msg.err { border-color: var(--err); } .msg.ok { border-color: var(--ok); }
.hide { display: none !important; }
</style></head><body>
<div class="head"><img src="{{LOGO}}" alt=""><div><h1>ComboPad <span id="ver"></span></h1><div class="sub" id="sub">iPad + Apple Pencil как графический планшет и второй монитор</div></div></div>

<div id="form">
  <label class="f" for="dir">Папка установки <span class="badge hide" id="upd"></span></label>
  <div class="row"><input type="text" id="dir" spellcheck="false"><button id="browse">Обзор…</button></div>
  <div class="hint" id="dirHint">Настройки и привязка iPad хранятся отдельно и при обновлении не меняются.</div>
  <div class="grp">Ярлыки</div>
  <div class="pair"><label class="chk"><input type="checkbox" id="desktop" checked> На рабочем столе</label><label class="chk"><input type="checkbox" id="startMenu" checked> В меню «Пуск»</label></div>
  <div class="grp">Дополнительно</div>
  <label class="chk"><input type="checkbox" id="autostart"> Запускать ComboPad вместе с Windows</label>
  <label class="chk"><input type="checkbox" id="launch" checked> Запустить ComboPad после установки</label>
</div>

<div id="progress" class="hide"><ul id="steps"></ul><div id="result"></div></div>

<div class="foot"><button id="cancel">Отмена</button><button class="primary" id="go">Установить</button></div>
<script>
const $ = (s) => document.querySelector(s);
let L = 'ru';
const EN = { 'iPad + Apple Pencil как графический планшет и второй монитор': 'iPad + Apple Pencil as a drawing tablet and second monitor', 'Папка установки': 'Install folder', 'Обзор…': 'Browse…',
  'Настройки и привязка iPad хранятся отдельно и при обновлении не меняются.': 'Settings and the iPad pairing are stored separately and kept on update.',
  'Ярлыки': 'Shortcuts', 'На рабочем столе': 'On the desktop', 'В меню «Пуск»': 'In the Start menu', 'Дополнительно': 'Options',
  'Запускать ComboPad вместе с Windows': 'Start ComboPad with Windows', 'Запустить ComboPad после установки': 'Launch ComboPad after installation',
  'Отмена': 'Cancel', 'Установить': 'Install', 'Обновить': 'Update', 'Переустановить': 'Reinstall', 'Откатить': 'Roll back', 'Закрыть': 'Close', 'Назад': 'Back', 'Закрыть и запустить': 'Close and launch',
  'обновление': 'update', 'уже стоит': 'installed', 'откат': 'rollback',
  'Установлена версия %s — обновится до новой. Настройки сохранятся.': 'Version %s is installed — it will be updated. Settings are kept.',
  'Эта версия уже установлена — переустановка ничего не потеряет.': 'This version is already installed — reinstalling keeps everything.',
  'Установлена более новая версия %s — будет откат на эту.': 'A newer version %s is installed — this will roll back to this one.',
  'Папка': 'Folder', 'Закрываю запущенную ComboPad': 'Closing the running ComboPad', 'Распаковываю программу': 'Unpacking the program', 'Создаю ярлыки': 'Creating shortcuts',
  'Запуск вместе с Windows': 'Start with Windows', 'Добавляю в «Установленные приложения»': 'Adding to “Installed apps”', 'Убираю лишнее': 'Cleaning up',
  'Не удалось установить: ': "Couldn't install: ", 'Готово! ComboPad установлена в ': 'Done! ComboPad is installed in ', ' Запускаю…': ' Launching…' };
const t = (x, a) => { const s = (L === 'en' && EN[x]) || x; return a === undefined ? s : s.replace('%s', a); };
const send = (m) => window.chrome.webview.postMessage(JSON.stringify(m));
const ICON = {
  ok: '<svg viewBox="0 0 24 24"><path d="M5 12.5l4.5 4.5L19 7.5" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/></svg>',
  warn: '<svg viewBox="0 0 24 24"><path d="M12 4l9 16H3zM12 10v4M12 17h.01" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>',
  err: '<svg viewBox="0 0 24 24"><path d="M6 6l12 12M18 6L6 18" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"/></svg>',
};
const STEPS = [['dir', 'Папка'], ['stop', 'Закрываю запущенную ComboPad'], ['copy', 'Распаковываю программу'], ['links', 'Создаю ярлыки'], ['sys', 'Запуск вместе с Windows'], ['reg', 'Добавляю в «Установленные приложения»'], ['clean', 'Убираю лишнее']];
const OPTS = ['desktop', 'startMenu', 'autostart'];
const touched = new Set();
OPTS.forEach((id) => $('#' + id).addEventListener('change', () => touched.add(id)));
let busy = false, finished = false;
const orig = new Map();
let lastDir = null;
function applyLang() {
  document.documentElement.lang = L;
  if (!orig.size) {
    const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
    for (let n = w.nextNode(); n; n = w.nextNode()) { if (n.nodeValue.trim() && !n.parentElement.closest('.langsw, script, #upd, #sub')) orig.set(n, n.nodeValue); }
  }
  for (const [n, ru] of orig) { const k = ru.trim(); n.nodeValue = L === 'en' && EN[k] ? ru.replace(k, EN[k]) : ru; }
  if (lastDir) setDir(lastDir);
  document.querySelectorAll('.langsw button').forEach((b) => b.classList.toggle('on', b.dataset.l === L));
}
function init(v) {
  $('#ver').textContent = v.version;
  L = v.lang === 'en' ? 'en' : 'ru';
  applyLang();
}
function setDir(v) {
  lastDir = v;
  $('#dir').value = v.dir;
  const badge = { update: 'обновление', reinstall: 'уже стоит', downgrade: 'откат' }[v.mode];
  $('#upd').classList.toggle('hide', !badge); if (badge) $('#upd').textContent = t(badge);
  if (v.opts) for (const id of OPTS) if (!touched.has(id)) $('#' + id).checked = !!v.opts[id];
  $('#go').textContent = t({ install: 'Установить', update: 'Обновить', reinstall: 'Переустановить', downgrade: 'Откатить' }[v.mode]);
  $('#sub').textContent = v.mode === 'update' ? t('Установлена версия %s — обновится до новой. Настройки сохранятся.', v.installed)
    : v.mode === 'reinstall' ? t('Эта версия уже установлена — переустановка ничего не потеряет.')
    : v.mode === 'downgrade' ? t('Установлена более новая версия %s — будет откат на эту.', v.installed)
    : t('iPad + Apple Pencil как графический планшет и второй монитор');
}
function step(id, state, text) {
  const li = document.querySelector('[data-step="' + id + '"]'); if (!li) return;
  li.className = state;
  li.querySelector('.mark').innerHTML = state === 'run' ? '<div class="spin"></div>' : (ICON[state] || '<div class="dot"></div>');
  li.querySelector('.t').textContent = text;
}
function fail(text) {
  busy = false;
  $('#result').innerHTML = '<div class="msg err"></div>'; $('#result .msg').textContent = t('Не удалось установить: ') + text;
  $('#cancel').textContent = t('Закрыть'); $('#cancel').disabled = false;
  $('#go').textContent = t('Назад'); $('#go').disabled = false; $('#go').dataset.back = '1';
}
function done(v) {
  busy = false; finished = true;
  const box = document.createElement('div'); box.className = 'msg ok';
  box.textContent = t('Готово! ComboPad установлена в ') + v.dir + '.' + (v.launch ? t(' Запускаю…') : '');
  $('#result').append(box);
  for (const w of v.warnings || []) { const e = document.createElement('div'); e.className = 'msg'; e.textContent = w; $('#result').append(e); }
  $('#cancel').classList.add('hide');
  $('#go').textContent = t(v.launch ? 'Закрыть и запустить' : 'Закрыть'); $('#go').disabled = false;
}
$('#browse').onclick = () => send({ cmd: 'browse', dir: $('#dir').value });
$('#dir').addEventListener('change', () => send({ cmd: 'check', dir: $('#dir').value }));
$('#cancel').onclick = () => { if (!busy) send({ cmd: 'close' }); };
$('#go').onclick = () => {
  if (finished) { send({ cmd: 'close' }); return; }
  if ($('#go').dataset.back) { delete $('#go').dataset.back; $('#progress').classList.add('hide'); $('#form').classList.remove('hide'); $('#cancel').textContent = t('Отмена'); send({ cmd: 'check', dir: $('#dir').value }); return; }
  if (!$('#dir').value.trim()) { $('#dir').focus(); return; }
  busy = true;
  $('#steps').innerHTML = STEPS.map(([id, label]) => '<li data-step="' + id + '"><span class="mark"><div class="dot"></div></span><span class="t">' + t(label) + '</span></li>').join('');
  $('#result').innerHTML = '';
  $('#form').classList.add('hide'); $('#progress').classList.remove('hide');
  $('#go').disabled = true; $('#cancel').disabled = true;
  send({ cmd: 'install', dir: $('#dir').value.trim(), launch: $('#launch').checked, lang: L,
    desktop: $('#desktop').checked, startMenu: $('#startMenu').checked, autostart: $('#autostart').checked });
};
document.addEventListener('keydown', (e) => { if (e.key === 'Enter' && !busy) $('#go').click(); if (e.key === 'Escape' && !busy && !finished) send({ cmd: 'close' }); });
document.querySelectorAll('.langsw button').forEach((b) => b.addEventListener('click', () => {
  if (busy || finished || L === b.dataset.l) return;
  L = b.dataset.l; applyLang(); send({ cmd: 'lang', lang: L });
}));
send({ cmd: 'ready' });
</script></body></html>`
