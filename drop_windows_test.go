//go:build windows

package records

import (
	"net"
	"os"
	"testing"

	"golang.org/x/sys/windows"
)

// Windows reports strip-owner exiting under a read as Winsock's reset, "An existing
// connection was forcibly closed by the remote host", as the watches that died read it.
func TestAWindowsResetIsADrop(t *testing.T) {
	err := &net.OpError{Op: "read", Net: "unix", Err: os.NewSyscallError("wsarecv", windows.WSAECONNRESET)}
	if !dropped(err) {
		t.Fatalf("%v isn't read as a drop", err)
	}
}
