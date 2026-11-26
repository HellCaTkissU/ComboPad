//go:build windows

// ComboPad-Setup-<версия>.exe — установщик ComboPad: внутри вся программа (payload.zip).
//
//	ComboPad-Setup-1.2.0.exe                       окно установки / обновления (как у Nora)
//	ComboPad-Setup-1.2.0.exe --yes [папка]         тихо: установить или обновить и запустить
//	ComboPad-Setup-1.2.0.exe --yes --no-start      … и не запускать
//	combopad-setup.exe --uninstall [--yes]   удаление (так вызывают «Установленные приложения»)
//	COMBOPAD_SETUP_SANDBOX=<папка>           песочница: ярлыки, автозапуск и запись «Приложений»
//	                                     не трогают систему, всё внутри этой папки
package main

import (
	"archive/zip"
	"bytes"
	_ "embed"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"time"
)

//go:embed payload.zip
var payload []byte

// Version подставляется при сборке: -ldflags "-X main.Version=1.2.3".
var Version = "0.0.0-dev"

const keepVersions = 3

func main() {
	var yes, uninstall, noStart, langSet, fromComboPad bool
	dir := ""
	// параметры, с которыми снова запустить ComboPad после обновления изнутри неё (профиль и т. п.)
	appArgs := ""
	lang = "ru" // интерфейс — русский по умолчанию; EN — переключателем в окне или --lang en
	for i := 1; i < len(os.Args); i++ {
		a := os.Args[i]
		switch strings.ToLower(a) {
		case "--yes", "-y", "/s", "--silent":
			yes = true
		case "--uninstall":
			uninstall = true
		case "--no-start":
			noStart = true
		case "--app-args":
			// запущен самой ComboPad («Обновить»): ошибки показать, ComboPad открыть в любом случае
			fromComboPad = true
			if i+1 < len(os.Args) {
				appArgs = os.Args[i+1]
				i++
			}
		case "--lang":
			if i+1 < len(os.Args) {
				lang = os.Args[i+1]
				langSet = true
				i++
			}
		default:
			if !strings.HasPrefix(a, "-") {
				dir = a
			}
		}
	}
	if dir != "" {
		if abs, err := filepath.Abs(dir); err == nil {
			dir = abs
		}
	}
	// Рабочая папка могла достаться от ComboPad (её папка app): пока она чья-то рабочая,
	// Windows не даёт её переименовать — обновление падало. Уходим из неё сразу.
	leaveWorkingDir()
	if uninstall {
		os.Exit(uninstallMain(yes))
	}
	self, _ := os.Executable()
	if dir == "" {
		dir = defaultDir()
	}
	if !langSet {
		if l := previousLang(dir); l != "" {
			lang = l // окно обновления — на языке уже установленной ComboPad
		}
	}
	var code int
	if yes {
		if fromComboPad {
			// Обновление из ComboPad: она запускает установщик и сразу выходит. Ждём её выхода — иначе
			// новая копия стартует, пока старая ещё закрывается, и уйдёт как «вторая» (копия ComboPad
			// могла быть запущена и не из папки установки, тогда stopApp её не увидит).
			if pp := os.Getppid(); pp > 0 {
				waitPidExit(pp, 15*time.Second)
			}
		}
		c := defaultChoices(dir)
		c.Lang = lang
		res := doInstall(self, dir, c, nil)
		if res.err != nil {
			fmt.Fprintln(os.Stderr, "install:", res.err)
			if fromComboPad {
				// обновление из ComboPad: не оставлять человека без программы — открыть прежнюю
				// (ничего не изменено) и сказать, что не так
				if !noStart {
					launchApp(dir, appArgs)
				}
				msgBox(T("Обновить ComboPad не удалось:\n\n")+res.err.Error(), "ComboPad", 0x30)
			}
			os.Exit(2)
		}
		if !noStart {
			launchApp(res.dir, appArgs)
		}
		os.Exit(0)
	}
	code, shown := installWithUI(self, dir)
	if !shown {
		code = installWithMessageBoxes(self, dir)
	}
	// временная папка окна установщика — не оставляем мусор
	for i := 0; i < 20; i++ {
		if os.RemoveAll(webviewDataDir()) == nil {
			break
		}
		time.Sleep(150 * time.Millisecond)
	}
	os.Exit(code)
}

// unpack раскладывает payload.zip в dir (через dir.tmp, чтобы не оставить половину).
func unpack(dir string) error {
	tmp := dir + ".tmp"
	_ = os.RemoveAll(tmp)
	zr, err := zip.NewReader(bytes.NewReader(payload), int64(len(payload)))
	if err != nil {
		return err
	}
	for _, f := range zr.File {
		// Compress-Archive из Windows PowerShell 5 пишет пути через «\» — приводим к «/»
		name := strings.ReplaceAll(f.Name, "\\", "/")
		isDir := strings.HasSuffix(name, "/") || f.FileInfo().IsDir()
		name = strings.TrimSuffix(name, "/")
		if name == "" {
			continue
		}
		dst := filepath.Join(tmp, filepath.FromSlash(name))
		if !strings.HasPrefix(dst, filepath.Clean(tmp)+string(os.PathSeparator)) {
			return fmt.Errorf("плохой путь в архиве: %s", f.Name)
		}
		if isDir {
			if err := os.MkdirAll(dst, 0o755); err != nil {
				return err
			}
			continue
		}
		if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
			return err
		}
		r, err := f.Open()
		if err != nil {
			return err
		}
		w, err := os.Create(dst)
		if err != nil {
			r.Close()
			return err
		}
		_, err = io.Copy(w, r)
		r.Close()
		if cerr := w.Close(); err == nil {
			err = cerr
		}
		if err != nil {
			return err
		}
	}
	_ = os.RemoveAll(dir)
	return os.Rename(tmp, dir)
}
