//go:build windows

package main

// Как в установщике Nora. Небольшое окно-диалог на WebView2 (для установщика): своя страница HTML, общение
// со страницей через postMessage, выбор папки стандартным окном Windows.

import (
	"path/filepath"
	"runtime"
	"sync"
	"syscall"
	"unsafe"

	"github.com/jchv/go-webview2/pkg/edge"
)

type htmlDialog struct {
	hwnd     uintptr
	chrome   *edge.Chromium
	mu       sync.Mutex
	queue    []func()
	onMsg    func(d *htmlDialog, msg string)
	canClose func() bool // false — крестик сейчас не закрывает окно (идёт установка)
}

var curDialog *htmlDialog

var dialogClass struct {
	once sync.Once
	name *uint16
}

// runHTMLDialog показывает окно с html и крутит его цикл сообщений до закрытия.
// false — WebView2 недоступен (окно не показано).
func runHTMLDialog(title string, w, h int, html string, d *htmlDialog) bool {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	pCoInitializeEx.Call(0, 2)

	dark := systemDark()
	dialogClass.once.Do(func() {
		dialogClass.name = u16("ComboPadSetupDialog")
		hinst, _, _ := pGetModuleHandleW.Call(0)
		cursor, _, _ := pLoadCursorW.Call(0, 32512)
		bg := uint32(0x00FAF5F3)
		if dark {
			bg = 0x001E0F0A
		}
		brush, _, _ := pCreateSolidBrush.Call(uintptr(bg))
		wc := wndClassEx{WndProc: syscall.NewCallback(dialogWndProc), Instance: hinst, Cursor: cursor, Background: brush, ClassName: dialogClass.name}
		wc.Size = uint32(unsafe.Sizeof(wc))
		pRegisterClassExW.Call(uintptr(unsafe.Pointer(&wc)))
	})
	dpi := int32(systemDPI())
	ww, wh := int32(w)*dpi/96, int32(h)*dpi/96
	var wa rect32
	pSystemParametersInfoW.Call(0x30, 0, uintptr(unsafe.Pointer(&wa)), 0)
	x, y := wa.Left+(wa.Right-wa.Left-ww)/2, wa.Top+(wa.Bottom-wa.Top-wh)/2
	hinst, _, _ := pGetModuleHandleW.Call(0)
	const style = 0x00C00000 | 0x00080000 | 0x00020000 // WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX
	hwnd, _, _ := pCreateWindowExW.Call(0, uintptr(unsafe.Pointer(dialogClass.name)), uintptr(unsafe.Pointer(u16(title))),
		style, uintptr(x), uintptr(y), uintptr(ww), uintptr(wh), 0, 0, hinst, 0)
	if hwnd == 0 {
		return false
	}
	d.hwnd = hwnd
	curDialog = d
	setWindowIcons(hwnd)
	setDarkTitle(hwnd, dark)
	pShowWindow.Call(hwnd, swShowNormal)
	pSetForegroundWindow.Call(hwnd)

	c := edge.NewChromium()
	c.DataPath = webviewDataDir()
	c.MessageCallback = func(msg string) {
		if d.onMsg != nil {
			d.onMsg(d, msg)
		}
	}
	d.chrome = c
	if !c.Embed(hwnd) {
		d.chrome = nil
		curDialog = nil
		pDestroyWindow.Call(hwnd)
		return false
	}
	if s, err := c.GetSettings(); err == nil {
		_ = s.PutAreDevToolsEnabled(false)
		_ = s.PutAreDefaultContextMenusEnabled(false)
		_ = s.PutIsStatusBarEnabled(false)
		_ = s.PutIsZoomControlEnabled(false)
	}
	if c2 := c.GetController().GetICoreWebView2Controller2(); c2 != nil {
		col := edge.COREWEBVIEW2_COLOR{A: 255, R: 0xF3, G: 0xF5, B: 0xFA}
		if dark {
			col = edge.COREWEBVIEW2_COLOR{A: 255, R: 0x0A, G: 0x0F, B: 0x1E}
		}
		_ = c2.PutDefaultBackgroundColor(col)
	}
	c.Resize()
	_ = c.Show()
	c.NavigateToString(html)
	c.Focus()

	var msg winMsg
	for {
		r, _, _ := pGetMessageW.Call(uintptr(unsafe.Pointer(&msg)), 0, 0, 0)
		if int32(r) <= 0 {
			break
		}
		pTranslateMessage.Call(uintptr(unsafe.Pointer(&msg)))
		pDispatchMessageW.Call(uintptr(unsafe.Pointer(&msg)))
	}
	curDialog = nil
	return true
}

// post выполняет f в потоке окна (все вызовы WebView2 — только оттуда).
func (d *htmlDialog) post(f func()) {
	d.mu.Lock()
	d.queue = append(d.queue, f)
	d.mu.Unlock()
	pPostMessageW.Call(d.hwnd, wmDialogRun, 0, 0)
}

// eval выполняет JS на странице (из любого потока).
func (d *htmlDialog) eval(js string) {
	d.post(func() {
		if d.chrome != nil {
			d.chrome.Eval(js)
		}
	})
}

// close закрывает окно (из любого потока).
func (d *htmlDialog) close() {
	d.post(func() { pDestroyWindow.Call(d.hwnd) })
}

func dialogWndProc(hwnd, msg, wp, lp uintptr) uintptr {
	d := curDialog
	var c *edge.Chromium
	if d != nil {
		c = d.chrome
	}
	switch msg {
	case wmSize:
		if c != nil {
			c.Resize()
		}
	case wmMove, wmMoving:
		if c != nil {
			_ = c.NotifyParentWindowPositionChanged()
		}
	case wmActivate:
		if wp&0xFFFF != 0 && c != nil {
			c.Focus()
		}
	case wmDpiChanged:
		r := (*rect32)(lpPtr(lp))
		pSetWindowPos.Call(hwnd, 0, uintptr(r.Left), uintptr(r.Top), uintptr(r.Right-r.Left), uintptr(r.Bottom-r.Top), 0x0014)
		return 0
	case wmDialogRun:
		if d != nil {
			d.mu.Lock()
			q := d.queue
			d.queue = nil
			d.mu.Unlock()
			for _, f := range q {
				f()
			}
		}
		return 0
	case wmClose:
		if d != nil && d.canClose != nil && !d.canClose() {
			return 0
		}
		pDestroyWindow.Call(hwnd)
		return 0
	case wmDestroy:
		pPostQuitMessage.Call(0)
		return 0
	}
	r, _, _ := pDefWindowProcW.Call(hwnd, msg, wp, lp)
	return r
}

// ---------- выбор папки (IFileOpenDialog с FOS_PICKFOLDERS — современное окно Windows) ----------

var (
	pCoCreateInstance            = ole32.NewProc("CoCreateInstance")
	pCoTaskMemFree               = ole32.NewProc("CoTaskMemFree")
	pSHCreateItemFromParsingName = shell32.NewProc("SHCreateItemFromParsingName")
	clsidFileOpenDialog          = guidOf(0xDC1C5A9C, 0xE88A, 0x4DDE, [8]byte{0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7})
	iidIFileOpenDialog           = guidOf(0xD57C7288, 0xD4AD, 0x4768, [8]byte{0xBE, 0x02, 0x9D, 0x96, 0x95, 0x32, 0xD9, 0x60})
	iidIShellItem                = guidOf(0x43826D1E, 0xE718, 0x42EE, [8]byte{0xBC, 0x55, 0xA1, 0xE2, 0x61, 0xC3, 0x7B, 0xFE})
)

type comGUID struct {
	Data1 uint32
	Data2 uint16
	Data3 uint16
	Data4 [8]byte
}

func guidOf(a uint32, b, c uint16, d [8]byte) comGUID { return comGUID{a, b, c, d} }

// comCall вызывает метод COM-объекта по номеру в таблице виртуальных методов.
func comCall(obj uintptr, idx int, args ...uintptr) uintptr {
	vtbl := *(*uintptr)(lpPtr(obj))
	fn := *(*uintptr)(lpPtr(vtbl + uintptr(idx)*unsafe.Sizeof(uintptr(0))))
	r, _, _ := syscall.SyscallN(fn, append([]uintptr{obj}, args...)...)
	return r
}

// pickFolder показывает окно выбора папки; start — с какой папки начать.
func pickFolder(owner uintptr, title, start string) (string, bool) {
	var dlg uintptr
	if r, _, _ := pCoCreateInstance.Call(uintptr(unsafe.Pointer(&clsidFileOpenDialog)), 0, 1 /*CLSCTX_INPROC_SERVER*/, uintptr(unsafe.Pointer(&iidIFileOpenDialog)), uintptr(unsafe.Pointer(&dlg))); r != 0 || dlg == 0 {
		return "", false
	}
	defer comCall(dlg, 2) // Release
	var opts uint32
	comCall(dlg, 10, uintptr(unsafe.Pointer(&opts)))      // GetOptions
	comCall(dlg, 9, uintptr(opts|0x20|0x40|0x800))        // SetOptions: PICKFOLDERS | FORCEFILESYSTEM | PATHMUSTEXIST
	comCall(dlg, 17, uintptr(unsafe.Pointer(u16(title)))) // SetTitle
	// Начинаем с ближайшей существующей папки.
	for dir := start; dir != ""; dir = filepath.Dir(dir) {
		if isDir(dir) {
			var item uintptr
			if r, _, _ := pSHCreateItemFromParsingName.Call(uintptr(unsafe.Pointer(u16(dir))), 0, uintptr(unsafe.Pointer(&iidIShellItem)), uintptr(unsafe.Pointer(&item))); r == 0 && item != 0 {
				comCall(dlg, 12, item) // SetFolder
				comCall(item, 2)
			}
			break
		}
		if filepath.Dir(dir) == dir {
			break
		}
	}
	if comCall(dlg, 3, owner) != 0 { // Show: отмена или ошибка
		return "", false
	}
	var item uintptr
	if comCall(dlg, 20, uintptr(unsafe.Pointer(&item))) != 0 || item == 0 { // GetResult
		return "", false
	}
	defer comCall(item, 2)
	var psz *uint16
	if comCall(item, 5, 0x80058000, uintptr(unsafe.Pointer(&psz))) != 0 || psz == nil { // GetDisplayName(SIGDN_FILESYSPATH)
		return "", false
	}
	defer pCoTaskMemFree.Call(uintptr(unsafe.Pointer(psz)))
	return utf16PtrToString(psz), true
}
