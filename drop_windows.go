//go:build windows

package records

import (
	"syscall"

	"golang.org/x/sys/windows"
)

// droppedErrno is Windows' word for a connection ended under a call: Winsock's reset
// ("forcibly closed by the remote host"), abort and shutdown, and the overlapped I/O
// errors Go's reads report for the same.
func droppedErrno(errno syscall.Errno) bool {
	switch errno {
	case windows.WSAECONNRESET, windows.WSAECONNABORTED, syscall.Errno(10058), // WSAESHUTDOWN
		windows.ERROR_NETNAME_DELETED, windows.ERROR_CONNECTION_ABORTED,
		windows.ERROR_BROKEN_PIPE, windows.ERROR_NO_DATA:
		return true
	}
	return false
}
