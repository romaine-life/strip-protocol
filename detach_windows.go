//go:build windows

package records

import (
	"os/exec"
	"syscall"

	"golang.org/x/sys/windows"
)

// detach gives the owner a hidden console, which the programs it runs share: with
// none, each console program would open a window of its own.
func detach(cmd *exec.Cmd) {
	cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true,
		CreationFlags: windows.CREATE_NO_WINDOW | windows.CREATE_NEW_PROCESS_GROUP | windows.CREATE_BREAKAWAY_FROM_JOB}
}

// stayInJob is for a parent whose job refuses breakaway.
func stayInJob(cmd *exec.Cmd) {
	cmd.SysProcAttr.CreationFlags &^= windows.CREATE_BREAKAWAY_FROM_JOB
}
