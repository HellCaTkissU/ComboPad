//go:build windows

package main

// Win32-помощники установщика (как в установщике Nora): реестр HKCU, процессы, ярлыки, окна.

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

var (
	kernel32 = syscall.NewLazyDLL("kernel32.dll")
	user32   = syscall.NewLazyDLL("user32.dll")
	shell32  = syscall.NewLazyDLL("shell32.dll")
	advapi32 = syscall.NewLazyDLL("advapi32.dll")
	gdi32    = syscall.NewLazyDLL("gdi32.dll")
	ole32    = syscall.NewLazyDLL("ole32.dll")
	dwmapi   = syscall.NewLazyDLL("dwmapi.dll")

	pMessageBoxW              = user32.NewProc("MessageBoxW")
	pRegisterClassExW         = user32.NewProc("RegisterClassExW")
	pCreateWindowExW          = user32.NewProc("CreateWindowExW")
	pDefWindowProcW           = user32.NewProc("DefWindowProcW")
	pGetMessageW              = user32.NewProc("GetMessageW")
	pTranslateMessage         = user32.NewProc("TranslateMessage")
	pDispatchMessageW         = user32.NewProc("DispatchMessageW")
	pPostMessageW             = user32.NewProc("PostMessageW")
	pRegisterWindowMessageW   = user32.NewProc("RegisterWindowMessageW")
	pPostQuitMessage          = user32.NewProc("PostQuitMessage")
	pDestroyWindow            = user32.NewProc("DestroyWindow")
	pSetForegroundWindow      = user32.NewProc("SetForegroundWindow")
	pShowWindow               = user32.NewProc("ShowWindow")
	pSendMessageW             = user32.NewProc("SendMessageW")
	pSetWindowPos             = user32.NewProc("SetWindowPos")
	pLoadCursorW              = user32.NewProc("LoadCursorW")
	pGetDpiForSystem          = user32.NewProc("GetDpiForSystem")
	pSystemParametersInfoW    = user32.NewProc("SystemParametersInfoW")
	pSetWindowTextW           = user32.NewProc("SetWindowTextW")
	pEnumWindows              = user32.NewProc("EnumWindows")
	pGetWindowThreadProcessId = user32.NewProc("GetWindowThreadProcessId")
	pGetModuleHandleW         = kernel32.NewProc("GetModuleHandleW")
	pGetLongPathNameW         = kernel32.NewProc("GetLongPathNameW")
	pOpenProcess              = kernel32.NewProc("OpenProcess")
	pCloseHandle              = kernel32.NewProc("CloseHandle")
	pWaitForSingleObject      = kernel32.NewProc("WaitForSingleObject")
	pTerminateProcess         = kernel32.NewProc("TerminateProcess")
	pQueryFullProcessImageW   = kernel32.NewProc("QueryFullProcessImageNameW")
	pCreateToolhelp32Snapshot = kernel32.NewProc("CreateToolhelp32Snapshot")
	pProcess32FirstW          = kernel32.NewProc("Process32FirstW")
	pProcess32NextW           = kernel32.NewProc("Process32NextW")
	pGetUserDefaultUILanguage = kernel32.NewProc("GetUserDefaultUILanguage")
	pCreateSolidBrush         = gdi32.NewProc("CreateSolidBrush")
	pCoInitializeEx           = ole32.NewProc("CoInitializeEx")
	pDwmSetWindowAttribute    = dwmapi.NewProc("DwmSetWindowAttribute")
	pExtractIconExW           = shell32.NewProc("ExtractIconExW")
	pRegOpenKeyExW            = advapi32.NewProc("RegOpenKeyExW")
	pRegQueryValueExW         = advapi32.NewProc("RegQueryValueExW")
	pRegSetValueExW           = advapi32.NewProc("RegSetValueExW")
	pRegDeleteValueW          = advapi32.NewProc("RegDeleteValueW")
	pRegCloseKey              = advapi32.NewProc("RegCloseKey")
	pRegCreateKeyExW          = advapi32.NewProc("RegCreateKeyExW")
	pRegDeleteTreeW           = advapi32.NewProc("RegDeleteTreeW")
)

const (
	hkcu         = 0x80000001
	runKey       = `Software\Microsoft\Windows\CurrentVersion\Run`
	wmClose      = 0x0010
	wmDestroy    = 0x0002
	wmMove       = 0x0003
	wmSize       = 0x0005
	wmActivate   = 0x0006
	wmMoving     = 0x0216
	wmDpiChanged = 0x02E0
	wmSetIcon    = 0x0080
	wmDialogRun  = 0x8000 + 7
	swShowNormal = 1
)

type wndClassEx struct {
	Size       uint32
	Style      uint32
	WndProc    uintptr
	ClsExtra   int32
	WndExtra   int32
	Instance   uintptr
	Icon       uintptr
	Cursor     uintptr
	Background uintptr
	MenuName   *uint16
	ClassName  *uint16
	IconSm     uintptr
}

type winMsg struct {
	Hwnd    uintptr
	Message uint32
	WParam  uintptr
	LParam  uintptr
	Time    uint32
	X, Y    int32
	Private uint32
}

type rect32 struct{ Left, Top, Right, Bottom int32 }

func u16(s string) *uint16 {
	p, _ := syscall.UTF16PtrFromString(s)
	return p
}

func lpPtr(lp uintptr) unsafe.Pointer { return *(*unsafe.Pointer)(unsafe.Pointer(&lp)) }

func utf16PtrToString(p *uint16) string {
	if p == nil {
		return ""
	}
	var s []uint16
	for ptr := unsafe.Pointer(p); ; ptr = unsafe.Add(ptr, 2) {
		c := *(*uint16)(ptr)
		if c == 0 || len(s) > 1024 {
			break
		}
		s = append(s, c)
	}
	return syscall.UTF16ToString(s)
}

func msgBox(text, title string, flags uintptr) int {
	r, _, _ := pMessageBoxW.Call(0, uintptr(unsafe.Pointer(u16(text))), uintptr(unsafe.Pointer(u16(title))), flags)
	return int(r)
}

func isFile(p string) bool {
	st, err := os.Stat(p)
	return err == nil && !st.IsDir()
}

func isDir(p string) bool {
	st, err := os.Stat(p)
	return err == nil && st.IsDir()
}

func longPath(p string) string {
	buf := make([]uint16, 1024)
	n, _, _ := pGetLongPathNameW.Call(uintptr(unsafe.Pointer(u16(p))), uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 || int(n) > len(buf) {
		return p
	}
	return syscall.UTF16ToString(buf[:n])
}

func samePath(a, b string) bool {
	if a == "" || b == "" {
		return false
	}
	return strings.EqualFold(filepath.Clean(longPath(a)), filepath.Clean(longPath(b)))
}

func systemDPI() uintptr {
	if pGetDpiForSystem.Find() == nil {
		if d, _, _ := pGetDpiForSystem.Call(); d != 0 {
			return d
		}
	}
	return 96
}

func systemDark() bool {
	s, typ, err := regGet(`Software\Microsoft\Windows\CurrentVersion\Themes\Personalize`, "AppsUseLightTheme")
	return err == nil && typ == 4 && s == ""
}

func setDarkTitle(hwnd uintptr, dark bool) {
	v := int32(0)
	if dark {
		v = 1
	}
	if pDwmSetWindowAttribute.Find() == nil {
		pDwmSetWindowAttribute.Call(hwnd, 20, uintptr(unsafe.Pointer(&v)), 4)
	}
}

// setWindowIcons — иконка окна из ресурсов самого exe (см. rsrc_windows_amd64.syso).
func setWindowIcons(hwnd uintptr) {
	self, _ := os.Executable()
	var big, small uintptr
	pExtractIconExW.Call(uintptr(unsafe.Pointer(u16(self))), 0, uintptr(unsafe.Pointer(&big)), uintptr(unsafe.Pointer(&small)), 1)
	if big != 0 {
		pSendMessageW.Call(hwnd, wmSetIcon, 1, big)
	}
	if small != 0 {
		pSendMessageW.Call(hwnd, wmSetIcon, 0, small)
	}
}

// systemLanguage — "ru" для русского, украинского, белорусского, казахского Windows, иначе "en".
func systemLanguage() string {
	id, _, _ := pGetUserDefaultUILanguage.Call()
	switch id & 0x3ff {
	case 0x19, 0x22, 0x23, 0x3f:
		return "ru"
	}
	return "en"
}

// ---------- реестр HKCU ----------

func regGet(path, name string) (string, uint32, error) {
	var key uintptr
	if r, _, _ := pRegOpenKeyExW.Call(hkcu, uintptr(unsafe.Pointer(u16(path))), 0, 0x20019, uintptr(unsafe.Pointer(&key))); r != 0 {
		return "", 0, fmt.Errorf("RegOpenKeyEx %d", r)
	}
	defer pRegCloseKey.Call(key)
	var typ, size uint32
	if r, _, _ := pRegQueryValueExW.Call(key, uintptr(unsafe.Pointer(u16(name))), 0, uintptr(unsafe.Pointer(&typ)), 0, uintptr(unsafe.Pointer(&size))); r != 0 {
		return "", 0, fmt.Errorf("RegQueryValueEx %d", r)
	}
	buf := make([]uint16, size/2+1)
	if r, _, _ := pRegQueryValueExW.Call(key, uintptr(unsafe.Pointer(u16(name))), 0, uintptr(unsafe.Pointer(&typ)), uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(&size))); r != 0 {
		return "", 0, fmt.Errorf("RegQueryValueEx %d", r)
	}
	if typ == 4 {
		return "", typ, nil
	}
	return syscall.UTF16ToString(buf), typ, nil
}

func regCreate(path string) error {
	var key uintptr
	r, _, _ := pRegCreateKeyExW.Call(hkcu, uintptr(unsafe.Pointer(u16(path))), 0, 0, 0, 0x20006, 0, uintptr(unsafe.Pointer(&key)), 0)
	if r != 0 {
		return fmt.Errorf("RegCreateKeyEx %d", r)
	}
	pRegCloseKey.Call(key)
	return nil
}

func regSet(path, name, value string) error {
	var key uintptr
	if r, _, _ := pRegOpenKeyExW.Call(hkcu, uintptr(unsafe.Pointer(u16(path))), 0, 0x20006|0x20019, uintptr(unsafe.Pointer(&key))); r != 0 {
		return fmt.Errorf("RegOpenKeyEx %d", r)
	}
	defer pRegCloseKey.Call(key)
	data, _ := syscall.UTF16FromString(value)
	if r, _, _ := pRegSetValueExW.Call(key, uintptr(unsafe.Pointer(u16(name))), 0, 1, uintptr(unsafe.Pointer(&data[0])), uintptr(len(data)*2)); r != 0 {
		return fmt.Errorf("RegSetValueEx %d", r)
	}
	return nil
}

func regSetDWORD(path, name string, v uint32) error {
	var key uintptr
	if r, _, _ := pRegOpenKeyExW.Call(hkcu, uintptr(unsafe.Pointer(u16(path))), 0, 0x20006, uintptr(unsafe.Pointer(&key))); r != 0 {
		return fmt.Errorf("RegOpenKeyEx %d", r)
	}
	defer pRegCloseKey.Call(key)
	if r, _, _ := pRegSetValueExW.Call(key, uintptr(unsafe.Pointer(u16(name))), 0, 4, uintptr(unsafe.Pointer(&v)), 4); r != 0 {
		return fmt.Errorf("RegSetValueEx %d", r)
	}
	return nil
}

func regDelete(path, name string) {
	var key uintptr
	if r, _, _ := pRegOpenKeyExW.Call(hkcu, uintptr(unsafe.Pointer(u16(path))), 0, 0x20006, uintptr(unsafe.Pointer(&key))); r != 0 {
		return
	}
	defer pRegCloseKey.Call(key)
	pRegDeleteValueW.Call(key, uintptr(unsafe.Pointer(u16(name))))
}

func regDeleteTree(path string) {
	pRegDeleteTreeW.Call(hkcu, uintptr(unsafe.Pointer(u16(path))))
}

// ---------- процессы ----------

type processEntry32 struct {
	Size            uint32
	Usage           uint32
	ProcessID       uint32
	DefaultHeapID   uintptr
	ModuleID        uint32
	Threads         uint32
	ParentProcessID uint32
	PriClassBase    int32
	Flags           uint32
	ExeFile         [260]uint16
}

func processPath(pid int) string {
	h, _, _ := pOpenProcess.Call(0x1000, 0, uintptr(pid))
	if h == 0 {
		return ""
	}
	defer pCloseHandle.Call(h)
	buf := make([]uint16, 1024)
	n := uint32(len(buf))
	if r, _, _ := pQueryFullProcessImageW.Call(h, 0, uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(&n))); r == 0 {
		return ""
	}
	return syscall.UTF16ToString(buf[:n])
}

// pidsByExe — процессы, запущенные именно из этого exe (по полному пути).
func pidsByExe(exe string) []int {
	snap, _, _ := pCreateToolhelp32Snapshot.Call(0x2, 0)
	if snap == 0 || snap == ^uintptr(0) {
		return nil
	}
	defer pCloseHandle.Call(snap)
	base := strings.ToLower(filepath.Base(exe))
	var out []int
	var e processEntry32
	e.Size = uint32(unsafe.Sizeof(e))
	for r, _, _ := pProcess32FirstW.Call(snap, uintptr(unsafe.Pointer(&e))); r != 0; r, _, _ = pProcess32NextW.Call(snap, uintptr(unsafe.Pointer(&e))) {
		if strings.ToLower(syscall.UTF16ToString(e.ExeFile[:])) != base {
			continue
		}
		if pid := int(e.ProcessID); samePath(processPath(pid), exe) {
			out = append(out, pid)
		}
	}
	return out
}

func waitPidExit(pid int, timeout time.Duration) bool {
	h, _, _ := pOpenProcess.Call(0x00100000, 0, uintptr(pid))
	if h == 0 {
		return true
	}
	defer pCloseHandle.Call(h)
	r, _, _ := pWaitForSingleObject.Call(h, uintptr(timeout.Milliseconds()))
	return r == 0
}

// stopApp закрывает ComboPad, запущенную из этого exe: сначала вежливо (закрыть окно),
// через 10 с — принудительно. ComboPad из других папок не трогается. true — была запущена.
func stopApp(exe string) bool {
	pids := pidsByExe(exe)
	if len(pids) == 0 {
		return false
	}
	want := map[uint32]bool{}
	for _, p := range pids {
		want[uint32(p)] = true
	}
	// ComboPad 0.7+ закрывается в трей по WM_CLOSE — сначала просим её выйти совсем.
	quitName, _ := syscall.UTF16PtrFromString("ComboPadQuit")
	quitMsg, _, _ := pRegisterWindowMessageW.Call(uintptr(unsafe.Pointer(quitName)))
	cb := syscall.NewCallback(func(hwnd, _ uintptr) uintptr {
		var pid uint32
		pGetWindowThreadProcessId.Call(hwnd, uintptr(unsafe.Pointer(&pid)))
		if want[pid] {
			if quitMsg != 0 {
				pPostMessageW.Call(hwnd, quitMsg, 0, 0)
			}
			pPostMessageW.Call(hwnd, wmClose, 0, 0)
		}
		return 1
	})
	pEnumWindows.Call(cb, 0)
	for _, p := range pids {
		if !waitPidExit(p, 10*time.Second) {
			if h, _, _ := pOpenProcess.Call(0x0001|0x00100000, 0, uintptr(p)); h != 0 {
				pTerminateProcess.Call(h, 1)
				pWaitForSingleObject.Call(h, 5000)
				pCloseHandle.Call(h)
			}
		}
	}
	return true
}

// startDetached запускает процесс, который переживёт установщик (флаги, заданные раньше, —
// например «без окна консоли» — сохраняются; добавляется только выход из job object).
func startDetached(cmd *exec.Cmd) error {
	if cmd.SysProcAttr == nil {
		cmd.SysProcAttr = &syscall.SysProcAttr{}
	}
	flags := cmd.SysProcAttr.CreationFlags
	cmd.SysProcAttr.CreationFlags = flags | 0x01000000 // CREATE_BREAKAWAY_FROM_JOB
	if err := cmd.Start(); err != nil {
		cmd2 := exec.Command(cmd.Path, cmd.Args[1:]...)
		cmd2.Dir = cmd.Dir
		// без «выхода из задания» (родитель его не разрешает) — та же команда, с той же строкой
		cmd2.SysProcAttr = &syscall.SysProcAttr{
			CreationFlags: flags,
			HideWindow:    cmd.SysProcAttr.HideWindow,
			CmdLine:       cmd.SysProcAttr.CmdLine,
		}
		if err2 := cmd2.Start(); err2 != nil {
			return err2
		}
		go cmd2.Wait()
		return nil
	}
	go cmd.Wait()
	return nil
}

func hideConsole(cmd *exec.Cmd) {
	cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: 0x08000000}
}
