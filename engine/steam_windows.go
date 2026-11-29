//go:build windows

package engine

import (
	"syscall"
	"unsafe"
)

func steamFromRegistry() string {
	key, _ := syscall.UTF16PtrFromString(`Software\Valve\Steam`)
	var k syscall.Handle
	if syscall.RegOpenKeyEx(syscall.HKEY_CURRENT_USER, key, 0, syscall.KEY_READ, &k) != nil {
		return ""
	}
	defer syscall.RegCloseKey(k)
	name, _ := syscall.UTF16PtrFromString("SteamPath")
	buf := make([]uint16, 1024)
	n, typ := uint32(len(buf)*2), uint32(0)
	if syscall.RegQueryValueEx(k, name, nil, &typ, (*byte)(unsafe.Pointer(&buf[0])), &n) != nil || typ != syscall.REG_SZ {
		return ""
	}
	return syscall.UTF16ToString(buf)
}
