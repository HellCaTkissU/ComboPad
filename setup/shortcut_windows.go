//go:build windows

package main

// Ярлыки .lnk через COM (IShellLinkW + IPersistFile) — без PowerShell. Установщик, который
// запускает PowerShell со сценарием, антивирусы принимают за вредоносный.

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"syscall"
	"unsafe"
)

var (
	pCoUninitialize = ole32.NewProc("CoUninitialize")

	clsidShellLink  = syscall.GUID{Data1: 0x00021401, Data2: 0, Data3: 0, Data4: [8]byte{0xC0, 0, 0, 0, 0, 0, 0, 0x46}}
	iidIShellLinkW  = syscall.GUID{Data1: 0x000214F9, Data2: 0, Data3: 0, Data4: [8]byte{0xC0, 0, 0, 0, 0, 0, 0, 0x46}}
	iidIPersistFile = syscall.GUID{Data1: 0x0000010B, Data2: 0, Data3: 0, Data4: [8]byte{0xC0, 0, 0, 0, 0, 0, 0, 0x46}}
)

// Номера методов в таблицах COM-интерфейсов.
const (
	vtQueryInterface   = 0
	vtRelease          = 2
	slGetPath          = 3
	slSetDescription   = 7
	slSetWorkingDir    = 9
	slSetArguments     = 11
	slSetIconLocation  = 17
	slSetPath          = 20
	pfLoad             = 5
	pfSave             = 6
	clsctxInprocServer = 1
	coinitApartment    = 2
	rpcEChangedMode    = 0x80010106
	slgpRawPath        = 4
	stgmRead           = 0
)

// COM-объект: первое поле — указатель на таблицу методов.
type comObject struct{ vtbl *[32]uintptr }

type comObj = *comObject

func (o *comObject) call(method int, args ...uintptr) uintptr {
	r, _, _ := syscall.SyscallN(o.vtbl[method], append([]uintptr{uintptr(unsafe.Pointer(o))}, args...)...)
	return r
}

func (o *comObject) release() { o.call(vtRelease) }

func hr(r uintptr, what string) error {
	if int32(r) < 0 {
		return fmt.Errorf("%s: 0x%08X", what, uint32(r))
	}
	return nil
}

// withShellLink — создать IShellLinkW на заблокированном потоке ОС с инициализированным COM.
func withShellLink(f func(link, file comObj) error) error {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	r, _, _ := pCoInitializeEx.Call(0, coinitApartment)
	if uint32(r) != rpcEChangedMode && int32(r) >= 0 {
		defer pCoUninitialize.Call()
	}
	var link comObj
	r, _, _ = pCoCreateInstance.Call(uintptr(unsafe.Pointer(&clsidShellLink)), 0, clsctxInprocServer,
		uintptr(unsafe.Pointer(&iidIShellLinkW)), uintptr(unsafe.Pointer(&link)))
	if err := hr(r, "CoCreateInstance(ShellLink)"); err != nil {
		return err
	}
	defer link.release()
	var file comObj
	if err := hr(link.call(vtQueryInterface, uintptr(unsafe.Pointer(&iidIPersistFile)), uintptr(unsafe.Pointer(&file))), "IPersistFile"); err != nil {
		return err
	}
	defer file.release()
	return f(link, file)
}

// createShortcut — ярлык lnk на target (с рабочей папкой, значком и описанием).
func createShortcut(lnk, target, workDir, icon, description string) error {
	return withShellLink(func(link, file comObj) error {
		for _, s := range []struct {
			m int
			v string
		}{{slSetPath, target}, {slSetArguments, ""}, {slSetWorkingDir, workDir}, {slSetDescription, description}} {
			if err := hr(link.call(s.m, uintptr(unsafe.Pointer(u16(s.v)))), "IShellLink"); err != nil {
				return err
			}
		}
		if err := hr(link.call(slSetIconLocation, uintptr(unsafe.Pointer(u16(icon))), 0), "SetIconLocation"); err != nil {
			return err
		}
		return hr(file.call(pfSave, uintptr(unsafe.Pointer(u16(lnk))), 1), "IPersistFile.Save")
	})
}

// shortcutTarget — куда ведёт ярлык ("" — не прочитать).
func shortcutTarget(lnk string) string {
	target := ""
	_ = withShellLink(func(link, file comObj) error {
		if err := hr(file.call(pfLoad, uintptr(unsafe.Pointer(u16(lnk))), stgmRead), "IPersistFile.Load"); err != nil {
			return err
		}
		buf := make([]uint16, 1024)
		if err := hr(link.call(slGetPath, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)), 0, slgpRawPath), "GetPath"); err != nil {
			return err
		}
		target = syscall.UTF16ToString(buf)
		return nil
	})
	return target
}

// applyShortcuts — «ComboPad.lnk» в «Пуске» и на рабочем столе по галочкам; снятая галочка
// удаляет только свой ярлык (ведущий на эту установку).
func applyShortcuts(dir string, c choices) error {
	exe, ico := longPath(appExe(dir)), filepath.Join(dir, "combopad.ico")
	desk, progs := linkFolders()
	var errs []error
	for _, f := range []struct {
		dir string
		on  bool
	}{{progs, c.StartMenu}, {desk, c.Desktop}} {
		if f.dir == "" {
			continue
		}
		lnk := filepath.Join(f.dir, "ComboPad.lnk")
		if f.on {
			_ = os.MkdirAll(f.dir, 0o755)
			if err := createShortcut(lnk, exe, filepath.Dir(exe), ico, T("ComboPad — iPad и Apple Pencil как графический планшет")); err != nil {
				errs = append(errs, err)
			}
		} else if isFile(lnk) && samePath(shortcutTarget(lnk), exe) {
			_ = os.Remove(lnk)
		}
	}
	return errors.Join(errs...)
}
